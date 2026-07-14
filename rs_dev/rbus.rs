use kernel::debugfs::Writer;
use kernel::prelude::*;
use kernel::error::{Result, Error, to_result};
use kernel::types::Opaque;
use kernel::uapi::buffer_head;
use kernel::{bindings, try_pin_init};
use kernel::str::{as_char_ptr_in_const_context, CString};
use kernel::sync::atomic::{Atomic, Relaxed};
use pin_init::{pin_data, pinned_drop, PinnedDrop, pin_init_from_closure};
use core::ffi;
use core::ptr::{addr_of_mut, write_bytes};

const ROOT_HUB_NAME: &CStr = c"rbus_root";

module! {
    type: RBusModule,
    name: "rcbus",
    authors: ["sukolenvo"],
    description: "Rbus module",
    license: "GPL",
}

#[pin_data]
struct RbusModule {
    #[pin]
    _rbus: RbusType,
}


impl kernel::InPlaceModule for MyRustModule {
    fn init(_module: &'static ThisModule) -> impl PinInit<Self, Error> {
        try_pin_init!(Self {
            _rbus <- RbusType::register(),
        })
    }
}

pub struct RbusDeviceOptions {
    name: CString,
}

#[pin_data(PinnedDrop)]
pub struct RbusDevice {
    #[pin]
    kdev: Opaque<bindings::device>,
}

#[pinned_drop]
impl PinnedDrop for RbusDevice {
    fn drop(self: Pin<&mut Self>) {
        unsafe {
            bindings::device_unregister(self.kdev.get());
        };
    }
}

pub struct RbusDriver {

}

#[pin_data(PinnedDrop)]
pub struct RbusType {
    #[pin]
    bus_t: Opaque<bindings::bus_type>,
    #[pin]
    root_hub: Opaque<bindings::device>,
    dev_counter: Atomic<i32>,
}

unsafe impl Sync for RbusType{}
unsafe impl Send for RbusType{}

#[pinned_drop]
impl PinnedDrop for RbusType {
    fn drop(self: Pin<&mut Self>) {
        pr_info!("Drop rbus!\n");
        unsafe {
            bindings::device_unregister(self.root_hub.get());
            bindings::bus_unregister(self.bus_t.get());
        };
    }
}

impl RbusType {

    pub fn register() -> impl PinInit<Self, Error> {
        unsafe {
            pin_init_from_closure(move |slot: *mut Self| {
                unsafe {
                    let bus_type = addr_of_mut!((*slot).bus_t);
                    let bus_type_ptr = Opaque::cast_into(bus_type);
                    write_bytes(bus_type_ptr, 0, 1);
                    (*bus_type_ptr).name = as_char_ptr_in_const_context(c"rbus");
                    (*bus_type_ptr).match_ = Some(rbus_match);
                    let result = bindings::bus_register(bus_type_ptr);

                    if result != 0 {
                        return to_result(result);
                    }

                    let root_hub = addr_of_mut!((*slot).root_hub);
                    let root_hub_ptr = Opaque::cast_into(root_hub);
                    write_bytes(root_hub_ptr, 0, 1);
                    (*root_hub_ptr).init_name = as_char_ptr_in_const_context(ROOT_HUB_NAME);
                    (*root_hub_ptr).bus = bus_type_ptr;
                    (*root_hub_ptr).release = Some(root_hub_release);
                    let dev_created_result = bindings::device_register(root_hub_ptr);

                    if dev_created_result != 0 {
                        bindings::bus_unregister(bus_type_ptr);
                    }

                    to_result(dev_created_result)
                }
            })
        }
    }

    pub unsafe fn register_rbus_device(self, dev: RbusDeviceOptions) -> Result<Pin<KBox<RbusDevice>>> {
        let rbus = self.bus_t.get();
        let parent = self.root_hub.get();
        KBox::try_pin_init(
            try_pin_init! {
                RbusDevice {
                    kdev <- Opaque::try_ffi_init(move |slot: *mut bindings::device| {
                        let mut val: bindings::device = pin_init::zeroed();
                        val.bus = rbus;
                        val.parent = parent;
                        let buf = unsafe {
                            bindings::kasprintf(bindings::GFP_KERNEL, 
                                as_char_ptr_in_const_context(c"%s%d"),
                            dev.name.as_char_ptr(),
                            self.dev_counter.fetch_add(1, Relaxed))
                        };
                        val.init_name = buf;
                        val.release = Some(rbus_device_release);
                        
                        unsafe { slot.write(val) };

                        let result = unsafe { bindings::device_register(slot) };
                        if result == 0 {
                            unsafe { bindings::kfree(buf as *const _) };
                        }
                        to_result(result)
                    })
                }
            },
            GFP_KERNEL
        )
    }

    pub fn register_rbus_driver(self, driver: RbusDriver) -> Result<()> {
        Ok(())
    }

}

unsafe extern "C" fn rbus_match(dev: *mut bindings::device, drv: *const bindings::device_driver) -> ffi::c_int {
    let name: &CStr = unsafe { CStr::from_ptr((*dev).init_name as *const _ as *const core::ffi::c_char) };
    if name == ROOT_HUB_NAME {
        return 0;
    }
    return 0;
}

unsafe extern "C" fn root_hub_release(dev: *mut bindings::device) {
    unsafe { bindings::kfree((*dev).init_name as *const _) };
}

unsafe extern "C" fn rbus_device_release(dev: *mut bindings::device) {

}