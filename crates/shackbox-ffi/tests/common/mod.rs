//! Shared by the end-to-end tests: a second AX.25 station ("N0CALL") that
//! talks to the global link through the real AFSK modem.
use aprs::Aprs;
use ax25link::{Config, Link};
use core::ffi::c_int;
use shackbox_modes::ax25_if::*;
use shackbox_modes::*;

/// Frequency samples (Q15 of 4000 Hz) to discriminator units (5 a Hz).
pub fn disc(f: i16) -> i16 {
    (f as f32 * 4000.0 / 32767.0 * 5.0) as i16
}

pub struct Remote {
    pub link: Link,
    pub modem: Aprs,
    /// Info fields of the UI frames heard, from the callsign that sent them.
    pub ui_heard: Vec<(String, Vec<u8>)>,
}

impl Remote {
    pub fn new() -> Remote {
        let mut modem = Aprs::new();
        modem.init();
        let mut link = Link::new(aprs::ax25::Addr::parse("N0CALL").unwrap(), Config::DEFAULT);
        link.listen(true);
        Remote {
            link,
            modem,
            ui_heard: Vec::new(),
        }
    }

    /// Our frames to audio, into the global side's demodulator.
    pub fn transmit(&mut self) -> bool {
        let mut any = false;
        let mut buf = [0u8; 400];
        while !self.modem.modulator.busy() {
            let Some(n) = self.link.poll_tx(&mut buf) else {
                break;
            };
            assert!(self.modem.modulator.send(&buf[..n]));
            let mut samples = Vec::new();
            while self.modem.modulator.busy() {
                samples.push(disc(self.modem.modulator.next_sample()));
            }
            samples.extend([0i16; 600]); // quiet after the frame
            unsafe { sbx_aprs_rx_samples(samples.as_ptr(), samples.len() as c_int) };
            any = true;
        }
        any
    }
}

/// The global side's frames to audio, into the remote's demodulator.
pub fn global_transmit(r: &mut Remote) {
    while sbx_aprs_tx_pending() != 0 {
        sbx_aprs_tx_start();
        let mut samples = Vec::new();
        let mut out = [0i16; 3];
        while unsafe { sbx_aprs_tx_sample(0, out.as_mut_ptr()) } != 0 {
            samples.extend(out.iter().map(|&f| disc(f)));
        }
        samples.extend([0i16; 600]);
        let Remote {
            link,
            modem,
            ui_heard,
        } = r;
        modem.rx_samples(&samples, &mut |frame| {
            link.rx_frame(frame);
            if let Some(f) = aprs::ax25::Frame::decode(frame) {
                if f.is_ui() {
                    ui_heard.push((f.src.call_str().to_string(), f.info.to_vec()));
                }
            }
        });
    }
}

/// One 100 ms step. `before` runs first (the BBS poll, if there is one).
pub fn step_with(r: &mut Remote, mut before: impl FnMut()) {
    before();
    global_transmit(r);
    r.transmit();
    sbx_ax25_tick(100);
    r.link.tick(100);
}
