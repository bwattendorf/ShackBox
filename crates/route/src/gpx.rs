//! Minimal GPX reading: the latitude and longitude of every `<trkpt>`,
//! `<rtept>` and `<wpt>` element, in file order, as the route.
//!
//! This is not a full XML parser: it scans the bytes for those start tags
//! and reads their `lat` and `lon` attributes (single or double quoted).
//! Everything else (namespaces, nested elements, elevation, time) is
//! ignored. It always moves forward, so a malformed file is skipped past,
//! never looped on. Points are integer 1e-7 degrees.

use crate::{decimal_e7, Point};

/// Read a GPX document's track/route/waypoint points into `out`, in order.
/// Returns (points written, points skipped: a bad or off-globe coordinate,
/// or no room left in `out`).
pub fn parse(bytes: &[u8], out: &mut [Point]) -> (usize, usize) {
    let mut written = 0;
    let mut skipped = 0;
    let mut i = 0;
    while i < bytes.len() {
        // Find the next start tag.
        let Some(lt) = pos(bytes, i, b'<') else { break };
        i = lt + 1;
        // A tag name: letters, digits, ':' (namespace).
        let name_start = i;
        while i < bytes.len() && is_name(bytes[i]) {
            i += 1;
        }
        let name = bytes.get(name_start..i).unwrap_or(&[]);
        if !is_point_tag(name) {
            continue;
        }
        // Read up to the element's '>' (or end).
        let attr_start = i;
        let gt = pos(bytes, i, b'>').unwrap_or(bytes.len());
        let attrs = bytes.get(attr_start..gt).unwrap_or(&[]);
        i = gt.saturating_add(1);
        match (attr(attrs, b"lat"), attr(attrs, b"lon")) {
            (Some(lat), Some(lon)) => match (decimal_e7(lat), decimal_e7(lon)) {
                (Some(lat_e7), Some(lon_e7)) => {
                    let p = Point { lat_e7, lon_e7 };
                    if !p.valid() {
                        skipped += 1;
                    } else if let Some(slot) = out.get_mut(written) {
                        *slot = p;
                        written += 1;
                    } else {
                        skipped += 1;
                    }
                }
                _ => skipped += 1,
            },
            _ => skipped += 1,
        }
    }
    (written, skipped)
}

/// The tag names whose `lat`/`lon` make a route point. The name may carry a
/// namespace prefix (`gpx:trkpt`): match the part after a ':'.
fn is_point_tag(name: &[u8]) -> bool {
    let local = match name.iter().rposition(|c| *c == b':') {
        Some(c) => name.get(c + 1..).unwrap_or(&[]),
        None => name,
    };
    local == b"trkpt" || local == b"rtept" || local == b"wpt"
}

fn is_name(c: u8) -> bool {
    c.is_ascii_alphanumeric() || c == b':' || c == b'_' || c == b'-'
}

fn pos(bytes: &[u8], from: usize, c: u8) -> Option<usize> {
    bytes
        .get(from..)
        .and_then(|s| s.iter().position(|b| *b == c))
        .map(|p| from + p)
}

/// The value of attribute `key` in `attrs` (`key="value"` or `key='value'`),
/// matching the whole attribute name so `lat` does not match `latitude`.
fn attr<'a>(attrs: &'a [u8], key: &[u8]) -> Option<&'a [u8]> {
    let mut i = 0;
    while i < attrs.len() {
        // Skip to the start of an attribute name.
        while i < attrs.len() && !is_name(attrs[i]) {
            i += 1;
        }
        let start = i;
        while i < attrs.len() && is_name(attrs[i]) {
            i += 1;
        }
        let name = attrs.get(start..i).unwrap_or(&[]);
        // Optional spaces, then '='.
        let mut j = i;
        while j < attrs.len() && attrs[j] == b' ' {
            j += 1;
        }
        if attrs.get(j) != Some(&b'=') {
            // No value: carry on from here (i already past the name).
            if i == start {
                i += 1;
            }
            continue;
        }
        j += 1;
        while j < attrs.len() && attrs[j] == b' ' {
            j += 1;
        }
        let quote = match attrs.get(j) {
            Some(&q) if q == b'"' || q == b'\'' => q,
            _ => {
                i = j.max(i + 1);
                continue;
            }
        };
        let vstart = j + 1;
        let vend = attrs
            .get(vstart..)
            .and_then(|s| s.iter().position(|b| *b == quote))
            .map(|p| vstart + p)?;
        if name == key {
            return attrs.get(vstart..vend);
        }
        i = vend + 1;
    }
    None
}
