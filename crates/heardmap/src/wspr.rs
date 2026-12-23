//! Read a wspr.live answer (ClickHouse `JSONEachRow`: one flat JSON object
//! per line) into map spots.
//!
//! The query in [`crate::query::wspr_live`] selects these fields:
//! `t` (unix seconds), `rx_sign`, `rx_loc` (receiver grid), `snr`, `band`,
//! `frequency` (Hz). Any other field is ignored. A line that is not a flat
//! object, or that has no usable grid, is skipped; a malformed answer can
//! only yield fewer spots, never a panic or a loop.

use crate::jsonrow::{object, parse_i64, parse_u64};
use crate::spot::{Collector, Raw, Source};

/// Parse `body` and place the spots into `c`. Returns the number of lines
/// that looked like objects (whether or not they became a spot); use
/// [`Collector::len`] for how many were kept.
pub fn parse(body: &[u8], c: &mut Collector<'_>) -> usize {
    let mut lines = 0;
    for line in body.split(|&b| b == b'\n') {
        if line.iter().all(|&b| matches!(b, b' ' | b'\t' | b'\r')) {
            continue;
        }
        let mut call: &[u8] = &[];
        let mut gridbuf = [0u8; 8];
        let mut gridlen = 0usize;
        let mut t: Option<i64> = None;
        let mut snr: Option<i16> = None;
        let mut band: i16 = 0;
        let mut freq: u64 = 0;

        let ok = object(line, |key, val, _is_str| match key {
            b"t" => t = parse_i64(val),
            b"rx_sign" => call = val,
            b"rx_loc" => {
                let n = val.len().min(gridbuf.len());
                if let (Some(dst), Some(src)) = (gridbuf.get_mut(..n), val.get(..n)) {
                    dst.copy_from_slice(src);
                    gridlen = n;
                }
            }
            b"snr" => snr = parse_i64(val).and_then(|v| i16::try_from(v).ok()),
            b"band" => {
                band = parse_i64(val)
                    .and_then(|v| i16::try_from(v).ok())
                    .unwrap_or(0)
            }
            b"frequency" => freq = parse_u64(val).unwrap_or(0),
            _ => {}
        });
        if !ok {
            continue;
        }
        lines += 1;
        c.add(Raw {
            call,
            grid: gridbuf.get(..gridlen).unwrap_or(&[]),
            freq_hz: freq,
            time_utc: t,
            snr_db: snr,
            band,
            source: Source::WsprLive,
        });
    }
    lines
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::spot::Spot;

    // Hand-written sample answers (made-up spots; our own call W1BAW is the
    // one we queried for; the receiver calls and grids are invented).
    const SAMPLE: &[u8] = br#"{"t":1766412000,"rx_sign":"K1ABC","rx_loc":"FN42","snr":-12,"band":14,"frequency":14097100}
{"t":1766412120,"rx_sign":"DL1XYZ","rx_loc":"JO31","snr":-18,"band":14,"frequency":14097102}
{"t":1766411880,"rx_sign":"VK2AAA","rx_loc":"QF56","snr":-24,"band":14,"frequency":14097099}
"#;

    #[test]
    fn reads_sample_newest_first() {
        let mut buf = [Spot::blank(); 16];
        let mut c = Collector::new(&mut buf, 42_000_000, -72_000_000, 1_766_413_000, 0);
        let lines = parse(SAMPLE, &mut c);
        assert_eq!(lines, 3);
        assert_eq!(c.len(), 3);
        // Newest first: 1766412120, 1766412000, 1766411880.
        assert_eq!(buf[0].time_utc, 1_766_412_120);
        assert_eq!(buf[0].call(), b"DL1XYZ");
        assert_eq!(buf[0].snr_db, -18);
        assert_eq!(buf[0].has_snr, 1);
        assert_eq!(buf[0].freq_hz, 14_097_102);
        assert_eq!(buf[2].time_utc, 1_766_411_880);
        assert!(buf[0].dist_m > 0);
    }

    #[test]
    fn skips_broken_lines() {
        let body = br#"{"t":100,"rx_sign":"K1ABC","rx_loc":"FN42","snr":-1,"band":14,"frequency":1}
not json at all
{"t":200,"rx_sign":"K2DEF","rx_loc":"ZZ99"}
{"t":300,"rx_sign":"K3GHI","rx_loc":"EM10","snr":-5,"band":7,"frequency":2}
"#;
        let mut buf = [Spot::blank(); 16];
        let mut c = Collector::new(&mut buf, 0, 0, 1000, 0);
        parse(body, &mut c);
        // Line 2 is not JSON (skipped), line 3 has a bad grid (counted as a
        // line but dropped): 2 placed.
        assert_eq!(c.len(), 2);
        assert_eq!(buf[0].time_utc, 300);
        assert_eq!(buf[1].time_utc, 100);
    }

    #[test]
    fn empty_body_is_fine() {
        let mut buf = [Spot::blank(); 4];
        let mut c = Collector::new(&mut buf, 0, 0, 0, 0);
        assert_eq!(parse(b"", &mut c), 0);
        assert_eq!(parse(b"\n\n  \n", &mut c), 0);
        assert_eq!(c.len(), 0);
    }
}
