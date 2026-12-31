//! A small map of the world, flat (longitude across, latitude down), and
//! where a locator is on it.
//!
//! The land is 240 x 80 cells of 1.5 by 2.25 degrees, made from Natural
//! Earth's 1:110m land (public domain): a bit each, north row first, west
//! first. Places are in hundredths of a degree, north and east positive.

use crate::gfx::{Gfx, Rect};

pub const COLS: u32 = 240;
pub const ROWS: u32 = 80;

static LAND: &[u8; 2400] = include_bytes!("land.bin");

/// Is the cell's middle on land?
pub fn land(col: u32, row: u32) -> bool {
    let at = (row * (COLS / 8) + col / 8) as usize;
    col < COLS && LAND.get(at).is_some_and(|&b| b & (0x80 >> (col % 8)) != 0)
}

/// The longitude of a column's middle.
pub fn lon_of(col: u32) -> i32 {
    -18_000 + col as i32 * 150 + 75
}

/// The latitude of a row's middle.
pub fn lat_of(row: u32) -> i32 {
    9_000 - row as i32 * 225 - 112
}

/// The cell a place is in, the edges kept inside.
pub fn cell_of(lat: i32, lon: i32) -> (u32, u32) {
    let col = ((lon + 18_000) / 150).clamp(0, COLS as i32 - 1);
    let row = ((9_000 - lat) / 225).clamp(0, ROWS as i32 - 1);
    (col as u32, row as u32)
}

/// The middle of a four character locator (`FN42`).
pub fn grid4(g: &[u8]) -> Option<(i32, i32)> {
    let [a, b, c, d] = *<&[u8; 4]>::try_from(g).ok()?;
    if !(b'A'..=b'R').contains(&a) || !(b'A'..=b'R').contains(&b) {
        return None;
    }
    if !c.is_ascii_digit() || !d.is_ascii_digit() {
        return None;
    }
    let lon = (a - b'A') as i32 * 2_000 + (c - b'0') as i32 * 200 + 100 - 18_000;
    let lat = (b - b'A') as i32 * 1_000 + (d - b'0') as i32 * 100 + 50 - 9_000;
    Some((lat, lon))
}

/// The map in `r`, each cell in the colour `ink(column, row, land)` gives.
/// Cells of one colour in a row are filled as one box.
pub fn draw(g: &mut Gfx, r: Rect, ink: impl Fn(u32, u32, bool) -> u32) {
    for row in 0..ROWS {
        let y = r.y + row * r.h / ROWS;
        let h = r.y + (row + 1) * r.h / ROWS - y;
        let mut from = 0;
        let mut was = ink(0, row, land(0, row));
        for col in 1..=COLS {
            let now = if col < COLS {
                ink(col, row, land(col, row))
            } else {
                !was
            };
            if now != was {
                let x = r.x + from * r.w / COLS;
                g.fill(Rect::new(x, y, r.x + col * r.w / COLS - x, h), was);
                (from, was) = (col, now);
            }
        }
    }
}

/// A square of `size` pixels on the map in `r`, its middle at a place.
pub fn dot(g: &mut Gfx, r: Rect, lat: i32, lon: i32, size: u32, ink: u32) {
    let x = (lon.clamp(-18_000, 18_000) + 18_000) as u32 * r.w / 36_000;
    let y = (9_000 - lat.clamp(-9_000, 9_000)) as u32 * r.h / 18_000;
    let x = r.x + x.saturating_sub(size / 2).min(r.w - size);
    let y = r.y + y.saturating_sub(size / 2).min(r.h - size);
    g.fill(Rect::new(x, y, size, size), ink);
}
