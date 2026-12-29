//! Messages of a MeshCore mesh, through a board of your own.
//!
//! A LoRa board (a Heltec V3, say) runs MeshCore's companion firmware with
//! Wi-Fi and listens on a TCP port. This crate speaks its companion protocol:
//! channels, messages and nearby nodes. The board does all the LoRa work; the
//! radio never sends LoRa.
//!
//! - [`frame`]: the TCP framing, both ways.
//! - [`msg`]: the commands we send and the replies we read.
//! - [`client`]: who asks what when, and what is kept for the screen.
//!
//! The firmware owns the socket. Text goes out only from [`Client::send`], that
//! is when the operator asked for it. Channel secrets and the board's Bluetooth
//! PIN are in the board's replies; they are skipped and never kept.
//!
//! Written from MeshCore's published companion protocol and, for the framing
//! and the contact layout, its companion firmware (MIT, Copyright (c) 2025
//! Scott Powell / rippleradios.com); see `docs/MESHCORE.md`.
//!
//! `no_std`, no allocation, no floating point.
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod client;
pub mod frame;
pub mod msg;

pub use client::{Channel, Client, Link, Message, Node, SendState, Target};

/// The longest companion frame ("MAX_FRAME_SIZE").
pub const FRAME_MAX: usize = 176;
/// The longest text of one message, bytes ("133 characters").
pub const TEXT_MAX: usize = 133;
/// The most text kept of a received one.
pub const TEXT_KEEP: usize = 164;
/// The longest name of a channel or a node.
pub const NAME_MAX: usize = 32;

/// Text of up to `N` bytes, always valid UTF-8, without control characters.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Text<const N: usize> {
    b: [u8; N],
    n: u8,
}

impl<const N: usize> Text<N> {
    pub const EMPTY: Text<N> = Text { b: [0; N], n: 0 };

    /// From the wire: up to the first NUL; what is not UTF-8 becomes `?`,
    /// control characters a space; cut between characters.
    pub fn from_wire(s: &[u8]) -> Text<N> {
        let mut t = Text::EMPTY;
        let s = &s[..s.iter().position(|&c| c == 0).unwrap_or(s.len())];
        for part in s.utf8_chunks() {
            for c in part.valid().chars() {
                if !t.push(if c.is_control() { ' ' } else { c }) {
                    return t;
                }
            }
            if !part.invalid().is_empty() && !t.push('?') {
                return t;
            }
        }
        t
    }

    fn push(&mut self, c: char) -> bool {
        let mut u = [0; 4];
        let u = c.encode_utf8(&mut u).as_bytes();
        let n = usize::from(self.n);
        if n + u.len() > N || n + u.len() > 255 {
            return false;
        }
        self.b[n..n + u.len()].copy_from_slice(u);
        self.n += u.len() as u8;
        true
    }

    pub fn as_str(&self) -> &str {
        core::str::from_utf8(&self.b[..usize::from(self.n)]).unwrap_or("")
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }
}
