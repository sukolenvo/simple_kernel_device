
use core::{ffi, marker::PhantomData};

use kernel::{bindings, fs::{Kiocb, *}, iov::*, miscdevice::*, prelude::*, sync::{CondVar, Mutex, new_condvar, new_mutex, poll::*}, types::Opaque, uapi::{POLL_IN, POLL_OUT, SIGIO, fasync_helper, kill_fasync}};
use pin_init::PinnedDrop;
use core::cmp::min;
use kernel::uapi;

#[pin_data]
pub struct RpipeModule {
    #[pin]
    _dev: RpipeDevice,
}

impl RpipeModule {
    pub fn init() -> impl PinInit<Self, Error> {
        try_pin_init!(Self {
            _dev <- RpipeDevice::new(),
        })
    }
}

struct CyclicBuffer {
    buffer: KVec<u8>,
    read_pos: usize,
    write_pos: usize,
}

impl CyclicBuffer {
    fn len_writable(&self) -> usize {
        if self.read_pos == self.write_pos {
            self.buffer.len() - 1
        } else if self.write_pos < self.read_pos {
            self.read_pos - self.write_pos - 1
        } else {
            self.buffer.len() - self.write_pos + self.read_pos - 1
        }
    }
}

#[repr(C)]
#[pin_data(PinnedDrop)]
struct RpipeDevice {
    #[pin]
    inner: Opaque<bindings::miscdevice>, // has to be first field in the stuct as file.private_date is casted to the device
    #[pin]
    buffer: Mutex<CyclicBuffer>,
    #[pin]
    read_cv: PollCondVar,
    #[pin]
    write_cv: PollCondVar,
    
    async_queue: *mut uapi::fasync_struct,
}

unsafe impl Send for RpipeDevice {}
unsafe impl Sync for RpipeDevice {}

#[pinned_drop]
impl PinnedDrop for RpipeDevice {
    fn drop(self: Pin<&mut Self>) {
        unsafe { bindings::misc_deregister(self.inner.get()) };
    }
}

struct FileOperations;

impl FileOperations {

    unsafe fn get_device(raw_file: &*mut bindings::file) -> &mut RpipeDevice {
        let dev_ptr = unsafe { (**raw_file).private_data };
        unsafe { &mut *dev_ptr.cast::<RpipeDevice>() }
    }

    unsafe extern "C" fn release(_inode: *mut bindings::inode, file: *mut bindings::file) -> ffi::c_int {
        let dev = unsafe { Self::get_device(&file) };
        dev.release(file);
        0
    }

    unsafe extern "C" fn read_iter(
        kiocb: *mut bindings::kiocb,
        iter: *mut bindings::iov_iter,
    ) -> isize {
        let kiocb: Kiocb<'_, Pin<KBox<RpipeDevice>>> = unsafe { Kiocb::from_raw(kiocb) };
        let dev = kiocb.file();
        let iov = unsafe { IovIterDest::from_raw(iter) };

        match dev.read_iter(kiocb, iov) {
            Ok(res) => res as isize,
            Err(err) => err.to_errno() as isize,
        }
    }

    unsafe extern "C" fn write_iter(
        kiocb: *mut bindings::kiocb,
        iter: *mut bindings::iov_iter,
    ) -> isize {
        let dev = unsafe { Self::get_device(&(*kiocb).ki_filp) };
        let kiocb: Kiocb<'_, Pin<KBox<RpipeDevice>>> = unsafe { Kiocb::from_raw(kiocb) };
        let iov = unsafe { IovIterSource::from_raw(iter) };

        match dev.write_iter(kiocb, iov) {
            Ok(res) => res as isize,
            Err(err) => err.to_errno() as isize,
        }
    }

    unsafe extern "C" fn poll(file: *mut bindings::file, wait: *mut bindings::poll_table_struct) -> bindings::__poll_t {
        let dev = unsafe { Self::get_device(&file) };
        let table = unsafe { PollTable::from_raw(wait)};
        let f = unsafe { File::from_raw_file(file) };
        dev.poll(f, table)
    }

    unsafe extern "C" fn fasync(fd: ffi::c_int, file: *mut bindings::file, mode: ffi::c_int) -> ffi::c_int {
        let dev = unsafe { Self::get_device(&file) };
        dev.fasync(fd, file, mode)
    }

    const OPS: bindings::file_operations = bindings::file_operations {
        poll: Some(Self::poll),
        fasync: Some(Self::fasync),
        release: Some(Self::release),
        read_iter: Some(Self::read_iter),
        write_iter: Some(Self::write_iter),
        ..pin_init::zeroed()
    };

    const fn build() -> &'static bindings::file_operations {
        &Self::OPS
    }
}

impl RpipeDevice {

    fn new() -> impl PinInit<Self, Error> {
        try_pin_init!(Self {
                inner <- Opaque::try_ffi_init(move |slot: *mut bindings::miscdevice| {
                    let mut dev: bindings::miscdevice = pin_init::zeroed();
                    dev.minor = bindings::MISC_DYNAMIC_MINOR as ffi::c_int;
                    dev.name = kernel::str::as_char_ptr_in_const_context(c"rpipe");
                    dev.fops = FileOperations::build();
                    unsafe { slot.write(dev) };

                    kernel::error::to_result(unsafe { bindings::misc_register(slot) })
                }),
                buffer <- new_mutex!(CyclicBuffer {
                    buffer: KVec::from_elem(0, 100, GFP_KERNEL)?,
                    read_pos: 0,
                    write_pos: 0,
                  }),
                read_cv <- PollCondVar::new(c"RpipeDvice::read", kernel::static_lock_class!()),
                write_cv <- PollCondVar::new(c"RpipeDvice::write", kernel::static_lock_class!()),
                async_queue: core::ptr::null_mut(),
            }
        )
    }

    fn read_iter(&self, kiocb: Kiocb<'_, Pin<KBox<RpipeDevice>>>, iov: &mut IovIterDest<'_>) -> Result<usize> {
        let mut guard = self.buffer.lock();

        while guard.read_pos == guard.write_pos {
            if is_non_block(&kiocb) {
                return Err(kernel::error::code::EAGAIN)
            }
            if self.read_cv.wait_interruptible(&mut guard) {
                return Err(kernel::error::code::ERESTARTSYS);
            }
        }

        let available = if guard.read_pos < guard.write_pos {
            guard.write_pos - guard.read_pos
        } else { // read > write, ie read till the end of the buffer
            guard.buffer.len() - guard.read_pos
        };

        let end = guard.read_pos + min(iov.len(), available);

        if guard.read_pos != end {
            let copied = iov.copy_to_iter(&guard.buffer[guard.read_pos..end]);
            guard.read_pos += copied;
            if guard.read_pos == guard.buffer.len() {
                guard.read_pos = 0;
            }
            self.write_cv.notify_all();
            return Ok(copied);
        }
        Ok(0)
    }

    fn write_iter(&mut self, kiocb: Kiocb<'_, Pin<KBox<RpipeDevice>>>, iov: &mut IovIterSource<'_>) -> Result<usize> {
        let mut guard = self.buffer.lock();
        while guard.len_writable() == 0 {
            if is_non_block(&kiocb) {
                return Err(kernel::error::code::EAGAIN)
            }
            if self.write_cv.wait_interruptible(&mut guard) {
                return Err(kernel::error::code::ERESTARTSYS);
            }
        }
        let available = min(guard.len_writable(), guard.buffer.len() - guard.write_pos);
        let end = guard.write_pos + min(iov.len(), available);

        if guard.write_pos != end {
            let start = guard.write_pos;
            let copied = iov.copy_from_iter(&mut guard.buffer.as_mut()[start..end]);
            guard.write_pos += copied;
            if guard.write_pos == guard.buffer.len() {
                guard.write_pos = 0;
            }
            self.read_cv.notify_all();
            unsafe { kill_fasync(&mut self.async_queue, SIGIO as i32, POLL_IN as i32) };
            return Ok(copied);
        }
        Ok(iov.len())
    }

    fn poll(&self, file: &File, wait: PollTable<'_>) -> u32 {
        let mut result = 0;

        let guard = self.buffer.lock();

        wait.register_wait(file, &self.read_cv);
        wait.register_wait(file, &self.write_cv);

        if guard.read_pos != guard.write_pos {
            result |= POLL_IN;
        }

        if guard.len_writable() > 0 {
            result |= POLL_OUT;
        }

        result
    }

    fn fasync(&mut self, fd: ffi::c_int, f: *mut bindings::file, mode: ffi::c_int) -> ffi::c_int {
        let result = unsafe { fasync_helper(fd, f as *mut _ as *mut uapi::file, mode, &mut self.async_queue as *mut *mut uapi::fasync_struct) };
        pr_alert!("Fasync init completed {:#x}. Result: {}\n", self.async_queue as usize, result);
        result
    }

    fn release(&mut self, f: *mut bindings::file) {
        let guard = self.buffer.lock();
        unsafe { fasync_helper(-1, f as *mut _ as *mut uapi::file, 0, &mut self.async_queue as *mut *mut uapi::fasync_struct) };
    }
}

fn is_non_block(kiocb: &Kiocb<'_, Pin<KBox<RpipeDevice>>>) -> bool {
    let raw = kiocb.as_raw();
    unsafe {
        let raw_file = (*raw).ki_filp;
        (*raw_file).f_flags & bindings::O_NONBLOCK != 0
    }
}