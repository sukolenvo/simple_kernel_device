mod proc;
mod rpipe;
mod rblk;
use core::marker::PhantomData;

use kernel::{
    bindings, device::Device, ffi,
    fs::{File, Kiocb, file::flags::{O_APPEND, O_TRUNC}}, 
    ioctl::_IOW, iov::{IovIterDest, IovIterSource}, 
    miscdevice::{MiscDevice, MiscDeviceOptions, MiscDeviceRegistration}, 
    new_mutex, num::TryIntoBounded, prelude::*, seq_file::{SeqFile, seq_print}, 
    sync::{Mutex, Arc}, types::{ARef, Opaque}, uapi::*,
    uaccess::*, ioctl::*, workqueue::*,
};
use crate::proc::*;
use crate::rpipe::*;
use crate::rblk::*;

module! {
    type: MyRustModule,
    name: "rskull",
    authors: ["sukolenvo"],
    description: "Rust implemetnation of cskull module",
    license: "GPL",
    params: {
        
    },
}

const QUANTUM: usize = 1024;
const QSET: usize = 4;

#[pin_data(PinnedDrop)]
struct MyRustModule {
    #[pin]
    _dev: MyMiscDeviceRegistration,
    #[pin]
    _proc: ProcRegistration<MyProcOpertions>,
    #[pin]
    _rpipe: RpipeModule,
    #[pin]
    _blk: RblkModule,
}

impl kernel::InPlaceModule for MyRustModule {
    fn init(_module: &'static ThisModule) -> impl PinInit<Self, Error> {
        pr_info!("Hello from Rust!\n");
        unsafe { GLOBAL_STATE.init(); }

        let proc_options = ProcOptions {
            name: c"rskull",
        };

        try_pin_init!(Self {
            _dev <- MyMiscDeviceRegistration::register(),
            _proc <- ProcRegistration::register(proc_options),
            _rpipe <- RpipeModule::init(),
            _blk <- RblkModule::register(),
        })
    }
}

#[pinned_drop]
impl PinnedDrop for MyRustModule {
    fn drop(self: Pin<&mut Self>) {
        pr_info!("Goodbye from Rust!\n");
        let mut state = GLOBAL_STATE.lock();
        state.clear();
    }
}

#[pin_data(PinnedDrop)]
struct MyMiscDeviceRegistration {
    #[pin]
    inner: Opaque<bindings::miscdevice>,
    _phantom: PhantomData<MyDevice>,
}

unsafe impl Send for MyMiscDeviceRegistration {}
unsafe impl Sync for MyMiscDeviceRegistration {}

const YA_IOC_MAGIC: u32 = 120;
const YA_IOC_S: u32 = _IOW::<ffi::c_int>(YA_IOC_MAGIC, 1);
const YA_IOC_T: u32 = _IOW::<ffi::c_int>(YA_IOC_MAGIC, 3);
const YA_IOC_Q: u32 = _IOW::<ffi::c_int>(YA_IOC_MAGIC, 5);
const YA_IOC_G: u32 = _IOW::<ffi::c_int>(YA_IOC_MAGIC, 7);
const YA_IOC_X: u32 = _IOW::<ffi::c_int>(YA_IOC_MAGIC, 9);
const YA_IOC_RESET: u32 = _IO(YA_IOC_MAGIC, 13);


impl MyMiscDeviceRegistration 
{
    pub fn register() -> impl PinInit<Self, Error> {
        try_pin_init!(Self {
            inner <- Opaque::try_ffi_init(move |slot: *mut bindings::miscdevice| {
                let options = MiscDeviceOptions {
                    name: c"rskull",
                };
                let mut dev: bindings::miscdevice = options.into_raw::<MyDevice>();
                unsafe { (*(dev.fops as *mut bindings::file_operations)).llseek = Some(Self::llseek) };

                unsafe { slot.write(dev) };

                kernel::error::to_result(unsafe { bindings::misc_register(slot) })
            }) ,
            _phantom: PhantomData,
        })
    }

    unsafe extern "C" fn llseek(f: *mut bindings::file, pos: bindings::loff_t, whence: ffi::c_int) -> bindings::loff_t {

        let state = GLOBAL_STATE.lock();
        let mut res = pos;
        if whence as u32 == SEEK_CUR {
            res = unsafe { (*f).f_pos } + pos;
        } else if whence as u32 == SEEK_END {
            res = state.size as i64 + pos;
        }
        if res < 0 {
            res = 0;
        }
        if pos > state.size as i64 {
            res = state.size as bindings::loff_t;
        }
        unsafe { (*f).f_pos = res };
        return res;
    }
}

#[pinned_drop]
impl PinnedDrop for MyMiscDeviceRegistration {
    fn drop(self: Pin<&mut Self>) {
        unsafe { bindings::misc_deregister(self.inner.get()) };
    }
}

struct MyProcOpertions;

impl ProcSeqOperations for MyProcOpertions {

    fn start() -> bool {
        return true;
    }

    fn stop() {}

    fn next(pos: usize) -> Option<usize> {
        let state = GLOBAL_STATE.lock();
        if pos * QUANTUM + QUANTUM < state.size {
            return Some(pos + 1);
        }
        None
    }

    fn show(writer: &SeqFile, pos: usize) {
        let state = GLOBAL_STATE.lock();
        if pos == 0 {
            seq_print!(writer, "rskull device, size {}\n", state.size);
        }
        if let Some(mut node) = state.node.as_ref() {
            for _ in 0..(pos / QSET) {
                if node.next.is_none() {
                    return;
                }
                node = node.next.as_ref().unwrap();
            }
            if !node.buffer.is_empty() {
                let data_item = &node.buffer[pos % QSET];
                seq_print!(writer, "  page {} is at {:#x}\n", pos, data_item as *const _ as usize);
            }
        }
    }
}

#[pin_data]
struct Data {
    node: Option<KBox<Node>>,
    size: usize,
}

impl Data {
    fn clear(&mut self) {
        let mut it = self.node.take();
        while let Some(mut boxed_node) = it {
            it = boxed_node.next.take();
        }
        self.size = 0;
    }
}

struct Node {
    buffer: KVec<KVec<u8>>,
    next: Option<KBox<Node>>,
}

kernel::sync::global_lock! {
    unsafe(uninit) static GLOBAL_STATE: Mutex<Data> = Data {
        node: None,
        size: 0,
    };
}

#[pin_data]
struct MyDevice {
    dev: ARef<Device>,
    append: bool,
}

#[vtable]
impl MiscDevice for MyDevice {
    type Ptr = Pin<KBox<Self>>;

    fn open(file: &File, misc: &MiscDeviceRegistration<Self>) -> Result<Self::Ptr> {
        let dev = ARef::from(misc.device());
        if file.flags() & O_TRUNC != 0 {
            let mut data = GLOBAL_STATE.lock();
            data.clear();
        }

        KBox::try_pin_init(
            try_pin_init! {
                MyDevice {
                    dev: dev,
                    append: file.flags() & O_APPEND != 0,
                }
            },
            GFP_KERNEL
        )
    }

    fn ioctl(_device: core::pin::Pin<&MyDevice>, _f: &File, cmd: u32, arg: usize) -> Result<isize> {
        if _IOC_TYPE(cmd) != YA_IOC_MAGIC {
            pr_alert!("Invalid IOC device type in cmd {:#x}\n", cmd);
            return Err(kernel::error::code::ENOTTY);
        }
        match cmd {
            YA_IOC_S => {
                if unsafe { !capable(CAP_SYS_ADMIN as ffi::c_int) } {
                    return Err(kernel::error::code::EPERM);
                }
                let ptr = UserPtr::from_addr(arg as usize);
                let mut reader = UserSlice::new(ptr, core::mem::size_of::<ffi::c_int>()).reader();
                let result = reader.read::<ffi::c_int>();
                match result {
                    Ok(val) => {
                        pr_alert!("IOC Set {}\n", val);
                    }
                    Err(errno) => {
                        pr_alert!("IOC Set error {:?}\n", errno);
                        return Err(errno);
                    }
                }
            }
            YA_IOC_T => {
                pr_alert!("IOC Tell {}\n", arg);
            }
            YA_IOC_G => {
                let ptr = UserPtr::from_addr(arg as usize);
                let mut writer = UserSlice::new(ptr, core::mem::size_of::<ffi::c_int>()).writer();
                let data: ffi::c_int = 88;
                let result = writer.write(&data);
                match result {
                    Ok(()) => {
                        pr_alert!("IOC Get success\n");
                    }
                    Err(errno) => {
                        pr_alert!("IOC Get error {:?}\n", errno);
                        return Err(errno);
                    }
                }
            }
            YA_IOC_Q => {
                pr_alert!("IOC Query\n");
                return Ok(90);
            }
            YA_IOC_X => {
                let ptr = UserPtr::from_addr(arg as usize);
                let (mut reader, mut writer) = UserSlice::new(ptr, core::mem::size_of::<ffi::c_int>()).reader_writer();
                let read_result = reader.read::<ffi::c_int>();
                match read_result {
                    Ok(val) => {
                        let data = val * 2 as ffi::c_int;
                        let write_result = writer.write(&data);
                        match write_result {
                            Ok(()) => {
                                pr_alert!("IOC Exchange {}\n", val);
                            }
                            Err(errno) => {
                                pr_alert!("IOC Exchange write error {:?}\n", errno);
                                return Err(errno);
                            }
                        }
                    }
                    Err(e) => {
                        pr_alert!("IOC Exchange read error {:?}\n", e);
                        return Err(e);
                    }
                }
            }
            YA_IOC_RESET => {
                pr_alert!("IOC reset\n");
            }
            _ => {
                pr_alert!("Unexpected IOC cmd {}\n", cmd);
                return Err(kernel::error::code::ENOTTY);
            }
        }
        return Ok(0);
    }

    fn read_iter(mut kiocb: Kiocb<'_, Self::Ptr>, iov: &mut IovIterDest<'_>) -> Result<usize> {
        let is_sync_kiocb =  unsafe { (*kiocb.as_raw()).ki_complete.is_none() };
        if is_sync_kiocb {
            pr_alert!("Performing sync AIO read\n");
            return aio_read_sync(&mut kiocb, iov);
        }
        let work = Arc::try_pin_init(
            try_pin_init!(
                AioWork {
                    kiocb: kiocb.as_raw(),
                    iov: iov.as_raw(),
                    work <- new_work!("AioWork::work"),
                }
            ), GFP_KERNEL
        )?;
        let _ = kernel::workqueue::system().enqueue(work);
        Err(kernel::error::code::EIOCBQUEUED)
    }

    fn write_iter(mut kiocb: Kiocb<'_, Self::Ptr>, iov: &mut IovIterSource<'_>) -> Result<usize> {
        let dev = kiocb.file();
        let mut data = GLOBAL_STATE.lock();
        let pos: usize = if dev.append {
            data.size
        } else {
            TryInto::<usize>::try_into(kiocb.ki_pos())?
        };
        if pos > data.size {
            return Err(kernel::error::code::EFAULT);
        }
        if data.node.is_none() {
            data.node = Option::Some(KBox::new(Node {
                buffer: KVec::new(),
                next: Option::None
            }, GFP_KERNEL)?)
        }
        let data_pos = pos / (QUANTUM * QSET);
        let mut node: &mut KBox<Node> = data.node.as_mut().unwrap();
        for _ in 0..data_pos {
            if node.next.is_none() {
                node.next = Option::Some(KBox::new(Node {
                    buffer: KVec::new(),
                    next: Option::None
                }, GFP_KERNEL)?) 
            }
            node = node.next.as_mut().unwrap();
        }
        let chunk_pos: usize = (pos % (QUANTUM * QSET)) / QUANTUM;
        if chunk_pos >= node.buffer.len() {
            node.buffer.push(KVec::new(), GFP_KERNEL)?;
        }
        let chunk: &mut KVec<u8> = &mut node.buffer[chunk_pos];
        if chunk.is_empty() {
            chunk.resize(QUANTUM.try_into()?, 0, GFP_KERNEL)?;
        }
        let offset = pos % QUANTUM;
        let count: usize = iov.copy_from_iter(&mut chunk[offset..]);

        if count + pos > data.size {
            data.size = count + pos;
        }

        *kiocb.ki_pos_mut() = TryInto::<i64>::try_into(pos + count)?;
        Ok(count)
    }
}

fn aio_read_sync(kiocb: &mut Kiocb<'_, Pin<KBox<MyDevice>>>, iov: &mut IovIterDest<'_>) -> Result<usize> {
    let data = GLOBAL_STATE.lock();
    if data.node.is_none() {
        return Ok(0);
    }
    if kiocb.ki_pos() >= data.size.try_into()? {
        return Ok(0);
    }
    let data_pos: usize = (kiocb.ki_pos() as usize) / (QUANTUM * QSET);
    let mut node = data.node.as_ref().unwrap();
    for _ in 0..data_pos {
        if let Some(next) = &node.next {
            node = next;
        }
    }

    let chunk_pos = ((kiocb.ki_pos() as usize) % (QUANTUM * QSET)) / QUANTUM;

    let offset:usize = kiocb.ki_pos() as usize % QUANTUM;

    let buffer_remain:usize = data.size - kiocb.ki_pos() as usize;

    let chunk: &KVec<u8> = &node.buffer[chunk_pos];
            
    let count = iov.copy_to_iter(&chunk[offset..core::cmp::min(buffer_remain + offset, QUANTUM)]);
    *kiocb.ki_pos_mut() = i64::try_from(count)? + kiocb.ki_pos();
    return Ok(count);
}

#[pin_data]
struct AioWork {
    kiocb: *mut bindings::kiocb,
    iov: *mut bindings::iov_iter,
    #[pin]
    work: Work<AioWork>,
}

unsafe impl Send for AioWork {}
unsafe impl Sync for AioWork {}

impl_has_work! {
    impl HasWork<Self> for AioWork { self.work }
}

impl WorkItem for AioWork {
    type Pointer = Arc<AioWork>;

    fn run(this: Arc<AioWork>) {
        pr_alert!("Performing async AIO read\n");
        unsafe {
            let mut kiocb = Kiocb::<'_, Pin<KBox<MyDevice>>>::from_raw(this.kiocb);
            let iov = IovIterDest::from_raw(this.iov);
            let mut copied = 0;
            let requested = iov.len();
            while copied < requested {
                let result = aio_read_sync(&mut kiocb, iov);
                match result {
                    Ok(size) => {
                        if size == 0 {
                            break;
                        }
                        copied += size;
                    }
                    Err(e) => {
                        unsafe {
                            let kiocb_raw = kiocb.as_raw();
                            if let Some(callback) = (*kiocb_raw).ki_complete {
                                callback(kiocb_raw, e.to_errno() as isize);
                                return;
                            }
                        };            
                    }
                }
            }
            unsafe {
                let kiocb_raw = kiocb.as_raw();
                if let Some(callback) = (*kiocb_raw).ki_complete {
                    callback(kiocb_raw, copied as isize);
                }
            };
        }
    }
}