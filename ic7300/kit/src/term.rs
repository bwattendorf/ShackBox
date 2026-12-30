//! A window of text that scrolls: what the decoders that write lines show.

use crate::gfx::{Gfx, Rect, BLACK, GREY, W, WHITE};
use crate::text::Text;

/// Characters a row holds.
pub const COLS: usize = 39;
/// Rows shown, from y = 42 to the status line.
pub const ROWS: usize = 9;

pub struct Term {
    rows: [Text<41>; ROWS],
    now: Text<41>,
    changes: u32,
    drawn: u32,
}

impl Default for Term {
    fn default() -> Self {
        Self::new()
    }
}

impl Term {
    pub const fn new() -> Self {
        Term {
            rows: [Text::new(); ROWS],
            now: Text::new(),
            changes: 0,
            drawn: 0,
        }
    }

    /// One character; the line that it ended, when it ended one.
    pub fn put(&mut self, c: u8) -> Option<Text<41>> {
        if c == b'\r' {
            return None;
        }
        if c != b'\n' {
            if !(32..127).contains(&c) {
                return None;
            }
            self.now.byte(c);
            self.changes = self.changes.wrapping_add(1);
        }
        if (c == b'\n' && !self.now.is_empty()) || self.now.len() >= COLS {
            let l = self.now;
            self.now.clear();
            self.line(l);
            return Some(l);
        }
        None
    }

    /// A whole line at once.
    pub fn line(&mut self, t: Text<41>) {
        self.rows.rotate_left(1);
        if let Some(last) = self.rows.last_mut() {
            *last = t;
        }
        self.changes = self.changes.wrapping_add(1);
    }

    pub fn clear(&mut self) {
        self.rows = [Text::new(); ROWS];
        self.now.clear();
        self.changes = self.changes.wrapping_add(1);
    }

    /// The finished lines and the one being written, oldest first.
    pub fn lines(&self) -> impl Iterator<Item = &str> {
        self.rows
            .iter()
            .chain(core::iter::once(&self.now))
            .map(|t| t.as_str())
            .filter(|s| !s.is_empty())
    }

    pub fn draw(&mut self, g: &mut Gfx, all: bool) {
        if !all && self.drawn == self.changes {
            return;
        }
        self.drawn = self.changes;
        // The line being written takes the last row, when there is one.
        let skip = (!self.now.is_empty()) as usize;
        let shown = self
            .rows
            .iter()
            .skip(skip)
            .chain(core::iter::once(&self.now).take(skip));
        for (i, t) in shown.enumerate() {
            let r = Rect::new(4, 42 + i as u32 * 17, W - 8, 16);
            let ink = if i + 1 == ROWS { WHITE } else { GREY };
            g.label(r, t.as_str(), 2, ink, BLACK);
        }
    }
}
