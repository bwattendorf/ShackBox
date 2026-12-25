//! The modem side of the MMDVM serial link, on stdin/stdout.
//!
//! This is a **test and development tool**, not firmware. It stands in for a
//! ShackBox radio acting as a hotspot modem so the Python host stand-in
//! (`firmware/tools/mmdvm_pi_stub.py`) can drive the whole chain on a PC:
//! the Python side writes host→modem frames to this process's stdin and
//! reads modem→host frames from its stdout, exactly as a Pi would over USB.
//!
//! Real MMDVM frames are handled by `crates/mmdvmmodem`. Because a real
//! modem's receive traffic comes off the air — which a PC cannot supply —
//! this tool also understands one **test-only** frame type, `0xF0`, that the
//! stand-in uses to say "pretend you just decoded this off-air frame" or to
//! flip the modem's own transmit enable. `0xF0` is NOT part of the MMDVM
//! protocol and is never emitted; the library never sees it.
//!
//! Usage: `mmdvm-modem-sim [--modes HEX] [--version TEXT]`
//!   `--modes`   built-in modes bitmask (0x01 D-STAR, 0x02 DMR, 0x04 YSF);
//!               default 0x07 (all three).
//!   `--version` the firmware text for Get Version; default "ShackBox MMDVM".

use std::io::{self, Read, Write};

use mmdvmmodem::{DmrControl, Framer, HostCmd, Modem, ModemMsg};

/// The test-only inject frame type. Not an MMDVM opcode.
const INJECT: u8 = 0xF0;

fn main() {
    let (modes, version) = parse_args();
    let mut modem = Modem::new(modes, version.as_bytes());
    let mut framer = Framer::new();

    let stdin = io::stdin();
    let stdout = io::stdout();
    let mut out = stdout.lock();

    let mut byte = [0u8; 1];
    let mut reader = stdin.lock();
    loop {
        match reader.read(&mut byte) {
            Ok(0) => break, // EOF: the "cable" was pulled; exit cleanly.
            Ok(_) => {
                if framer.push_byte(byte[0]).is_some() {
                    if let Some(frame) = framer.frame() {
                        // Copy out so the borrow on `framer` ends before we
                        // might feed it again.
                        let mut buf = [0u8; mmdvmmodem::MAX_FRAME];
                        let n = frame.len().min(buf.len());
                        buf[..n].copy_from_slice(&frame[..n]);
                        if handle(&mut modem, &buf[..n], &mut out).is_err() {
                            break; // stdout closed.
                        }
                    }
                }
            }
            Err(ref e) if e.kind() == io::ErrorKind::Interrupted => continue,
            Err(_) => break,
        }
    }
}

fn parse_args() -> (u8, String) {
    let mut modes = 0x07u8;
    let mut version = String::from("ShackBox MMDVM");
    let mut args = std::env::args().skip(1);
    while let Some(a) = args.next() {
        match a.as_str() {
            "--modes" => {
                if let Some(v) = args.next() {
                    let v = v.trim_start_matches("0x");
                    if let Ok(n) = u8::from_str_radix(v, 16) {
                        modes = n & 0x07;
                    }
                }
            }
            "--version" => {
                if let Some(v) = args.next() {
                    version = v;
                }
            }
            _ => {}
        }
    }
    (modes, version)
}

/// Handle one whole frame. Real MMDVM frames go through the modem; the
/// test-only `0xF0` frame drives injected receive traffic and the enable.
fn handle(modem: &mut Modem, frame: &[u8], out: &mut impl Write) -> io::Result<()> {
    match frame.get(2).copied() {
        Some(INJECT) => handle_inject(modem, frame, out),
        Some(_) => match HostCmd::parse(frame) {
            Ok(cmd) => {
                let (reply, _tx) = modem.on_host(&cmd);
                if let Some(msg) = reply {
                    write_msg(&msg, out)?;
                }
                Ok(())
            }
            // A malformed/unknown real frame is just dropped, as a modem
            // would; nothing is written, nothing panics.
            Err(_) => Ok(()),
        },
        None => Ok(()),
    }
}

/// The test-only inject handler. Payload byte 0 is the sub-type.
fn handle_inject(modem: &mut Modem, frame: &[u8], out: &mut impl Write) -> io::Result<()> {
    let p = match mmdvmmodem::frame::payload(frame) {
        Some(p) => p,
        None => return Ok(()),
    };
    let sub = match p.first().copied() {
        Some(s) => s,
        None => return Ok(()),
    };
    let body = p.get(1..).unwrap_or(&[]);
    let emit = |m: Option<ModemMsg>, out: &mut dyn Write| -> io::Result<()> {
        if let Some(msg) = m {
            let mut buf = [0u8; mmdvmmodem::MAX_FRAME];
            if let Ok(n) = msg.write(&mut buf) {
                out.write_all(&buf[..n])?;
                out.flush()?;
            }
        }
        Ok(())
    };
    match sub {
        0x01 => {
            // Flip the modem's own transmit enable (test control).
            modem.set_tx_enabled(body.first().copied().unwrap_or(0) != 0);
            Ok(())
        }
        0x10 => match to_array::<41>(body) {
            Some(a) => emit(modem.rx_dstar_header(&a), out),
            None => Ok(()),
        },
        0x11 => match to_array::<12>(body) {
            Some(a) => emit(modem.rx_dstar_data(&a), out),
            None => Ok(()),
        },
        0x12 => emit(modem.rx_dstar_lost(), out),
        0x13 => emit(modem.rx_dstar_eot(), out),
        0x18 => {
            let ctrl = DmrControl::from_byte(body.first().copied().unwrap_or(0));
            match body.get(1..).and_then(to_array::<33>) {
                Some(a) => emit(modem.rx_dmr(ctrl, &a), out),
                None => Ok(()),
            }
        }
        0x1D => {
            let ctrl = DmrControl::from_byte(body.first().copied().unwrap_or(0));
            emit(modem.rx_dmr_lost(ctrl), out)
        }
        0x20 => match to_array::<120>(body) {
            Some(a) => emit(modem.rx_ysf(&a), out),
            None => Ok(()),
        },
        0x22 => emit(modem.rx_ysf_lost(), out),
        _ => Ok(()),
    }
}

fn to_array<const N: usize>(b: &[u8]) -> Option<[u8; N]> {
    if b.len() != N {
        return None;
    }
    let mut a = [0u8; N];
    a.copy_from_slice(b);
    Some(a)
}

fn write_msg(msg: &ModemMsg, out: &mut impl Write) -> io::Result<()> {
    let mut buf = [0u8; mmdvmmodem::MAX_FRAME];
    if let Ok(n) = msg.write(&mut buf) {
        out.write_all(&buf[..n])?;
        out.flush()?;
    }
    Ok(())
}
