use core::marker::PhantomData;

use kernel::{prelude::*, bindings, ffi, seq_file::{SeqFile}};
use super::__LOG_PREFIX;

pub struct ProcOptions {
    pub name: &'static CStr,
}

#[pin_data(PinnedDrop)]
pub struct ProcRegistration<T: ProcSeqOperations> {
    #[pin]
    seq_ops: bindings::seq_operations,
    #[pin]
    options: ProcOptions,
    _phantom: PhantomData<T>,
}

impl <T: ProcSeqOperations> ProcRegistration<T> {
    pub fn register(options: ProcOptions) -> impl PinInit<Self, Error> {

        let init = move|slot: *mut Self| {
            let name: *const u8 = kernel::str::as_char_ptr_in_const_context(options.name);
            let options_ptr = unsafe { core::ptr::addr_of_mut!((*slot).options) };
            unsafe { options_ptr.write(options) };
            
            let seq_ops = ProcSeqOperationsTable::<T>::build();
            let seq_ops_field = unsafe { core::ptr::addr_of_mut!((*slot).seq_ops) };
            unsafe { seq_ops_field.write(*seq_ops) };

            let entry = unsafe { proc_create_seq_private(name, 0, core::ptr::null_mut(), seq_ops_field, 0, core::ptr::null_mut()) };
            if entry.is_null() {
                return Err(EFAULT);
            }

            unsafe { (*slot)._phantom = PhantomData };
            Ok(())
        };

        unsafe { pin_init::pin_init_from_closure(init) }
    }
}

#[pinned_drop]
impl <T: ProcSeqOperations> PinnedDrop for ProcRegistration<T> {

    fn drop(self: Pin<&mut Self>) {
        let name = kernel::str::as_char_ptr_in_const_context(self.options.name);
        unsafe { remove_proc_entry(name, core::ptr::null_mut()) }
    }
}


unsafe extern "C" {
    /// see <linux/proc_fs.h> for details. 
    pub fn proc_create_seq_private(
        name: *const ffi::c_char,
        mode: bindings::umode_t,
        parent: *mut bindings::proc_dir_entry,
        ops: *mut bindings::seq_operations,
        state_size: ffi::c_uint,
        data: *mut ffi::c_void,
    ) -> *mut bindings::proc_dir_entry;

    /// see <linux/proc_fs.h> for details.
    pub unsafe fn remove_proc_entry(name: *const ffi::c_char, parent: *mut bindings::proc_dir_entry);
}

pub trait ProcSeqOperations {

    fn start() -> bool;

    fn stop();

    fn next(pos: usize) -> Option<usize>;

    fn show(f: &SeqFile, pos: usize);
}

struct ProcSeqOperationsTable<T: ProcSeqOperations>(PhantomData<T>);

impl<T: ProcSeqOperations> ProcSeqOperationsTable<T> {

    unsafe extern "C" fn start(m: *mut bindings::seq_file, pos: *mut bindings::loff_t) -> *mut ffi::c_void {
        let pos_value = unsafe { pos.as_ref() };
        if pos_value != Some(&0) {
            return core::ptr::null_mut();
        }
        if T::start() {
            return 1 as *mut ffi::c_void;
        }
        return core::ptr::null_mut();
    }

    unsafe extern "C" fn stop(_m: *mut bindings::seq_file, _v: *mut ffi::c_void) {
        T::stop();;
    }

    unsafe extern "C" fn next(_m: *mut bindings::seq_file, v: *mut ffi::c_void, pos: *mut bindings::loff_t) -> *mut ffi::c_void {
        unsafe { *pos += 1 };
        let pos_value = v as usize;
        let res = T::next(pos_value - 1);
        pr_alert!("Next({}) = {:?}", pos_value, res);
        if let Some(next) = res {
            return (next + 1) as *mut ffi::c_void;
        }
    
        return core::ptr::null_mut();
    }

    unsafe extern "C" fn show(m: *mut bindings::seq_file, v: *mut ffi::c_void) -> ffi::c_int {
        let writer = unsafe { SeqFile::from_raw(m) };
        let pos = v as usize - 1;
        T::show(writer, pos);
        return 0;
    }

    const OPS: bindings::seq_operations = bindings::seq_operations {
        show: Some(Self::show),
        start: Some(Self::start),
        stop: Some(Self::stop),
        next: Some(Self::next),
    };

    const fn build() -> &'static bindings::seq_operations {
        return &Self::OPS;
    }
}