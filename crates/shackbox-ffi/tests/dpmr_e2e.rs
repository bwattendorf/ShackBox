//! A whole dPMR call through the C functions (`sbx_dpmr_*`), using the
//! dpmr crate's test-only encoder.
#![allow(clippy::unwrap_used, clippy::indexing_slicing)]

#[path = "../../dpmr/tests/common/mod.rs"]
mod common;

use common::*;
use dpmr::{End, Header};
use shackbox_modes::dpmr_if::*;

#[test]
fn call_through_the_c_interface() {
    assert_eq!(core::mem::size_of::<SbxDpmrEvent>(), 132);
    assert_eq!(core::mem::size_of::<SbxDpmrCounts>(), 32);
    let mut r = Lcg(5);
    let h = Header {
        mt: 0,
        called: 0x00_0042,
        calling: 0x12_3456,
        mode: 1,
        format: 1,
        ..Default::default()
    };
    let sfs: Vec<Super> = (0..3)
        .map(|i| superframe(h.called, h.calling, 1, i, &mut r))
        .collect();
    let e = End {
        end_type: 1,
        arq: 0,
        tx_wait: 0,
        status: 7,
    };
    let x = modulate(
        &call(&h, 21, &sfs, &e),
        &Channel {
            offset_hz: 250.0,
            noise_hz: 150.0,
            ..Default::default()
        },
    );
    assert_eq!(sbx_dpmr_init(), 0);
    let mut evs = vec![];
    for c in x.chunks(960) {
        unsafe { sbx_dpmr_push(c.as_ptr(), c.len() as i32) };
        loop {
            let mut o = core::mem::MaybeUninit::<SbxDpmrEvent>::uninit();
            if unsafe { sbx_dpmr_read(o.as_mut_ptr()) } == 0 {
                break;
            }
            evs.push(unsafe { o.assume_init() });
        }
    }
    let hdr: Vec<_> = evs.iter().filter(|e| e.kind == SBX_DPMR_HEADER).collect();
    assert_eq!(hdr.len(), 1);
    assert_eq!(
        (hdr[0].called, hdr[0].calling, hdr[0].cc, hdr[0].mode),
        (0x42, 0x123456, 21, 1)
    );
    let frames: Vec<_> = evs.iter().filter(|e| e.kind == SBX_DPMR_FRAME).collect();
    assert_eq!(frames.len(), 12);
    for (k, f) in frames.iter().enumerate() {
        assert_eq!(f.crc_ok, 1);
        assert_eq!(f.frame as usize, k % 4);
        assert_eq!(f.sld, (k / 4) as u32);
        assert_eq!(f.cc, if k % 2 == 1 { 21 } else { -1 });
        for t in 0..4 {
            assert_eq!(f.tch[t], sfs[k / 4].tch[(k % 4) * 4 + t]);
        }
    }
    let ids: Vec<_> = evs
        .iter()
        .filter(|e| e.kind == SBX_DPMR_IDS)
        .map(|e| (e.called, e.calling))
        .collect();
    assert_eq!(ids, vec![(0x42, 0x123456); 3]);
    let ends: Vec<_> = evs.iter().filter(|e| e.kind == SBX_DPMR_END).collect();
    assert_eq!(ends.len(), 1);
    assert_eq!(
        (ends[0].crc_ok, ends[0].end_type, ends[0].status),
        (1, 1, 7)
    );
    let mut c = SbxDpmrCounts::default();
    unsafe { sbx_dpmr_counts(&mut c) };
    assert_eq!(
        (c.headers, c.frames, c.ends, c.lost, c.dropped),
        (1, 12, 1, 0, 0)
    );
}
