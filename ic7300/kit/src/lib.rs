//! The layer between the radio and an app.
//!
//! An app implements [`App`] and knows nothing of the radio's SDK: only
//! `sys` spells its names. On a PC `sys` is a made-up radio ([`fake`]), so
//! an app's whole life runs in a host test and its screen can be saved as a
//! picture.
//!
//! Receive only: there is no way here to key the radio.
//!
//! What runs where, on the radio:
//! - `audio` (a timer interrupt, no floating point): 48 kHz to 12 kHz, into
//!   a ring;
//! - `tick`, `touch`, `key` (the radio's own screen thread): short and
//!   without floating point: the clock, tuning, showing and hiding;
//! - `work` (the app's thread, the lowest priority): everything else.
#![cfg_attr(target_os = "none", no_std)]

pub mod card;
pub mod decim;
pub mod gfx;
pub mod ring;
pub mod shell;
pub mod term;
pub mod text;
pub mod world;

#[cfg(not(target_os = "none"))]
pub mod sim;
#[cfg(target_os = "none")]
#[path = "sys.rs"]
pub mod sys;
#[cfg(not(target_os = "none"))]
#[path = "fake.rs"]
pub mod sys;
#[cfg(not(target_os = "none"))]
pub use sys as fake;

pub use gfx::Gfx;
pub use shell::{App, Clock, Ctl, Shell};
pub use term::Term;
pub use text::Text;

/// Audio the apps get, samples a second.
pub const RATE: u32 = 12_000;

/// The radio's hooks for one app: the functions the module file names, and
/// the app's memory (zeroed, in .bss).
#[macro_export]
macro_rules! app {
    ($app:ty, $ring:expr) => {
        #[cfg(target_os = "none")]
        mod hooks {
            use super::*;
            // SAFETY: a Shell's zero bytes are a valid, idle one (its doc).
            static SHELL: $crate::Shell<$app, { $ring }> =
                unsafe { core::mem::MaybeUninit::zeroed().assume_init() };

            #[no_mangle]
            extern "C" fn on_audio(x: *const i16) {
                // SAFETY: the SDK gives 36 samples a call.
                SHELL.audio(unsafe { &*x.cast::<[i16; $crate::decim::BLOCK]>() });
            }
            #[no_mangle]
            extern "C" fn on_tick() {
                SHELL.tick(worker);
            }
            #[no_mangle]
            extern "C" fn on_touch() {
                SHELL.touch();
            }
            #[no_mangle]
            extern "C" fn on_key(key: u32) -> u32 {
                SHELL.key(key)
            }
            #[no_mangle]
            extern "C" fn on_launch() {
                SHELL.launch();
            }
            #[no_mangle]
            extern "C" fn on_stop() {
                SHELL.close();
            }
            extern "C" fn worker(_: *mut core::ffi::c_void) {
                SHELL.run();
            }
            #[panic_handler]
            fn panic(_: &core::panic::PanicInfo) -> ! {
                SHELL.died()
            }
        }
    };
}
