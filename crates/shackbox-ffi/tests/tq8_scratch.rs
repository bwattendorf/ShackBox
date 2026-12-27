//! A call into the `tq8` interface that is cut in the middle for good (its
//! task suspended): `sbx_tq8_scratch_wipe` leaves nothing of the decrypted key
//! in the heap. In a file of its own: it watches every allocation.
use std::alloc::{GlobalAlloc, Layout, System};
use std::os::raw::{c_int, c_void};
use std::sync::atomic::{AtomicPtr, AtomicUsize, Ordering::SeqCst};

use shackbox_modes as _;

const SIZE: usize = std::mem::size_of::<tq8::p12::Scratch>();
static AT: AtomicPtr<u8> = AtomicPtr::new(std::ptr::null_mut());
static CALLS: AtomicUsize = AtomicUsize::new(0);

struct Watch;
unsafe impl GlobalAlloc for Watch {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 {
        CALLS.fetch_add(1, SeqCst);
        let p = System.alloc(l);
        if l.size() == SIZE {
            AT.store(p, SeqCst);
        }
        p
    }
    unsafe fn dealloc(&self, p: *mut u8, l: Layout) {
        CALLS.fetch_add(1, SeqCst);
        if l.size() == SIZE {
            AT.store(std::ptr::null_mut(), SeqCst);
        }
        System.dealloc(p, l)
    }
}
#[global_allocator]
static HEAP: Watch = Watch;

extern "C" {
    fn sbx_tq8_scratch_wipe() -> c_int;
    fn sbx_tq8_p12_seal(
        p12: *const u8,
        p12_len: c_int,
        file_pass: *const u8,
        file_pass_len: c_int,
        seal_pass: *const u8,
        seal_pass_len: c_int,
        rounds: u32,
        salt: *const u8,
        iv: *const u8,
        out: *mut u8,
        out_cap: c_int,
        go: Option<extern "C" fn(*mut c_void, c_int) -> c_int>,
        ctx: *mut c_void,
    ) -> c_int;
}

const P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_form.p12");
const PASS: &[u8] = b"rhodeisland73";

/// where `what` is in the working memory as it is now
fn found(what: &[u8]) -> bool {
    let p = AT.load(SeqCst);
    assert!(!p.is_null());
    let all = unsafe { std::slice::from_raw_parts(p, SIZE) };
    all.windows(what.len()).any(|w| w == what)
}

static mut KEY: Vec<u8> = Vec::new();
static mut SEEN: (usize, usize, usize) = (0, 0, 0); // asked, with the key there, and after the wipe

/// asked in the middle of the sums: here the task could be stopped for good
extern "C" fn cut(_: *mut c_void, _: c_int) -> c_int {
    unsafe {
        let key = (*std::ptr::addr_of!(KEY)).as_slice();
        SEEN.0 += 1;
        if found(key) {
            SEEN.1 += 1;
            let calls = CALLS.load(SeqCst);
            assert_eq!(sbx_tq8_scratch_wipe() as usize, SIZE);
            assert_eq!(CALLS.load(SeqCst), calls, "the heap was asked");
            SEEN.2 += found(key) as usize;
            assert!(std::slice::from_raw_parts(AT.load(SeqCst), SIZE)
                .iter()
                .all(|&b| b == 0));
            assert_eq!(sbx_tq8_scratch_wipe(), 0);
            return 0;
        }
    }
    1
}

#[test]
fn nothing_of_the_key_is_left_when_its_task_is_ended() {
    assert_eq!(unsafe { sbx_tq8_scratch_wipe() }, 0);
    {
        let mut s = tq8::p12::Scratch::new();
        let o = tq8::p12::open(P12, PASS, &mut s).unwrap();
        unsafe { KEY = o.key_der.to_vec() };
    }
    let mut out = [0u8; 4096];
    let r = unsafe {
        sbx_tq8_p12_seal(
            P12.as_ptr(),
            P12.len() as c_int,
            PASS.as_ptr(),
            PASS.len() as c_int,
            PASS.as_ptr(),
            PASS.len() as c_int,
            50_000,
            [1u8; 16].as_ptr(),
            [2u8; 16].as_ptr(),
            out.as_mut_ptr(),
            out.len() as c_int,
            Some(cut),
            std::ptr::null_mut(),
        )
    };
    assert_eq!(r, -18);
    let seen = unsafe { SEEN };
    assert_eq!((seen.1, seen.2), (1, 0), "{seen:?}");
    // a call that came to its end leaves nothing to wipe
    assert_eq!(unsafe { sbx_tq8_scratch_wipe() }, 0);
}
