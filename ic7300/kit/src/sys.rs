//! The SDK's functions (JJ1BBY's ic_cfw_apps, sdk/include/ic705.h and
//! ic705_ui.h, 0.2.3), as safe calls. Only integers and pointers cross: the
//! SDK is built with the "softfp" calling convention and Rust with the hard
//! one, which differ for floating point only.

use core::ffi::c_void;

mod c {
    use super::c_void;
    extern "C" {
        pub fn ic_module_stopping() -> i32;
        pub fn ic_launcher_open() -> i32;
        pub fn ic_launcher_epoch() -> u32;
        pub fn ic_input_grab(on: i32);
        pub fn ic_touch(x: *mut u32, y: *mut u32) -> i32;
        pub fn ic_log(msg: *const u8);
        pub fn ic_thread_start(f: extern "C" fn(*mut c_void), arg: *mut c_void, stack: u32) -> u32;
        pub fn ic_sleep_ms(ms: u32);
        pub fn ic_overlay_open(top: u32, height: u32) -> i32;
        pub fn ic_overlay_show(on: i32);
        pub fn ic_gfx_fill(x: u32, y: u32, w: u32, h: u32, argb: u32);
        pub fn ic_gfx_text(x: u32, y: u32, s: *const u8, scale: i32, argb: u32) -> u32;
        pub fn ic_clock(c: *mut super::RawClock);
        pub fn ic_frequency_hz() -> u32;
        pub fn ic_radio_tune(hz: u32) -> i32;
        pub fn ic_setting_int(key: *const u8) -> i32;
        pub fn ic_setting_set(key: *const u8, text: *const u8) -> i32;
        pub fn ic_settings_load() -> i32;
        pub fn ic_settings_save() -> i32;
        pub fn ic_file_open(path: *const u8, write: i32) -> i32;
        pub fn ic_file_write(h: i32, buf: *const c_void, len: u32) -> i32;
        pub fn ic_file_close(h: i32) -> i32;
    }
}

/// `struct ic_clock`: the radio's local time.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct RawClock {
    pub sec: u8,
    pub min: u8,
    pub hour: u8,
    pub day: u8,
    pub month: u8,
    pub year: u16,
}

/// A thread's function.
pub type ThreadFn = extern "C" fn(*mut c_void);

// SAFETY, all of them: the SDK's functions keep no pointer after they
// return, every string given is ended with 0 ([`crate::text::Text`]), and
// each is called from the kind of place its header asks for (see `shell`).

pub fn module_stopping() -> bool {
    unsafe { c::ic_module_stopping() != 0 }
}
pub fn launcher_open() -> bool {
    unsafe { c::ic_launcher_open() != 0 }
}
pub fn launcher_epoch() -> u32 {
    unsafe { c::ic_launcher_epoch() }
}
pub fn input_grab(on: bool) {
    unsafe { c::ic_input_grab(on as i32) }
}
pub fn touch() -> Option<(u32, u32)> {
    let (mut x, mut y) = (0u32, 0u32);
    (unsafe { c::ic_touch(&mut x, &mut y) } != 0).then_some((x, y))
}
pub fn log(s: &core::ffi::CStr) {
    unsafe { c::ic_log(s.as_ptr().cast()) }
}
pub fn thread_start(f: ThreadFn, stack: u32) -> bool {
    unsafe { c::ic_thread_start(f, core::ptr::null_mut(), stack) != 0 }
}
pub fn sleep_ms(ms: u32) {
    unsafe { c::ic_sleep_ms(ms) }
}
pub fn overlay_open() -> bool {
    unsafe { c::ic_overlay_open(0, crate::gfx::H) == 1 }
}
pub fn overlay_show(on: bool) {
    unsafe { c::ic_overlay_show(on as i32) }
}
pub fn fill(x: u32, y: u32, w: u32, h: u32, argb: u32) {
    unsafe { c::ic_gfx_fill(x, y, w, h, argb) }
}
/// `s` ended with 0.
pub fn text(x: u32, y: u32, s: &[u8], scale: u32, argb: u32) {
    if s.last() == Some(&0) {
        unsafe { c::ic_gfx_text(x, y, s.as_ptr(), scale as i32, argb) };
    }
}
pub fn clock() -> RawClock {
    let mut k = RawClock::default();
    unsafe { c::ic_clock(&mut k) };
    k
}
pub fn frequency() -> u32 {
    unsafe { c::ic_frequency_hz() }
}
pub fn tune(hz: u32) -> bool {
    unsafe { c::ic_radio_tune(hz) == 0 }
}
pub fn settings_load() {
    unsafe { c::ic_settings_load() };
}
pub fn settings_save() -> bool {
    unsafe { c::ic_settings_save() == 1 }
}
pub fn setting(key: &core::ffi::CStr) -> i32 {
    unsafe { c::ic_setting_int(key.as_ptr().cast()) }
}
/// `value` ended with 0.
pub fn setting_set(key: &core::ffi::CStr, value: &[u8]) -> bool {
    value.last() == Some(&0)
        && unsafe { c::ic_setting_set(key.as_ptr().cast(), value.as_ptr()) == 1 }
}
/// `path` ended with 0; `mode` 1 = a new file, 2 = add to one. A handle, or
/// negative.
pub fn file_open(path: &[u8], mode: i32) -> i32 {
    if path.last() != Some(&0) {
        return -1;
    }
    unsafe { c::ic_file_open(path.as_ptr(), mode) }
}
pub fn file_write(h: i32, b: &[u8]) -> i32 {
    unsafe { c::ic_file_write(h, b.as_ptr().cast(), b.len() as u32) }
}
pub fn file_close(h: i32) -> i32 {
    unsafe { c::ic_file_close(h) }
}
