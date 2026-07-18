use kernel::block::mq::gen_disk::GenDisk;
use kernel::block::mq::*;
use kernel::block::*;
use kernel::debugfs::Writer;
use kernel::prelude::*;
use kernel::sync::{aref::ARef, Arc, new_mutex, Mutex};
use kernel::alloc::KVBox;
use pin_init;
use core::ptr::addr_of_mut;

const CAPACITY: u64 = 1024*1024*1024;

#[pin_data]
pub struct RblkModule {
    #[pin]
    disk: GenDisk<RblkDevice>,
}

impl RblkModule {
    pub fn register() -> impl PinInit<Self, Error> {
        unsafe {
            pin_init::pin_init_from_closure(move |slot: *mut Self| {
                let device = KBox::new(RblkDevice {
                    storage: unsafe { KVBox::new_uninit(GFP_KERNEL)?.assume_init() },
                }, GFP_KERNEL)?;
                let tagset: Arc<TagSet<RblkDevice>> = Arc::pin_init(TagSet::new(1, 4, 1), GFP_KERNEL)?;
                let disk = gen_disk::GenDiskBuilder::new()
                    .capacity_sectors(CAPACITY / SECTOR_SIZE as u64)
                    .physical_block_size(4096)?
                    .logical_block_size(SECTOR_SIZE)?
                    .build(fmt!("rblk"), tagset, device)?;

                let mut f_disk = addr_of_mut!((*slot).disk);
                f_disk.write(disk);
                Ok(())
            })
        }
    }
}

unsafe impl Send for RblkModule {}
unsafe impl Sync for RblkModule {}

struct RblkDevice {
    storage: KVBox<[u8; CAPACITY as usize]>,
}

#[vtable]
impl Operations for RblkDevice {
    type QueueData = KBox<RblkDevice>;

    fn queue_rq(queue_data: &RblkDevice, rq: ARef<Request<Self>>, is_last: bool) -> Result {
        let _ = Request::end_ok(rq);
        Ok(())
    }

    fn commit_rqs(_queue_data: &RblkDevice) {
    }

    fn complete(rq: ARef<Request<Self>>) {
    }
}