//! The screen: boxes and 5x7 text on the radio's 480 x 272 picture.
//!
//! Every text has its own box: the box is painted, then the text, cut at the
//! box's edge. So nothing overlaps and no old letters stay.

use crate::sys;
use crate::text::Text;

pub const W: u32 = 480;
pub const H: u32 = 272;

pub const BLACK: u32 = 0xFF00_0000;
pub const WHITE: u32 = 0xFFFF_FFFF;
pub const GREY: u32 = 0xFF9A_9A9A;
pub const DARK: u32 = 0xFF39_3839;
pub const EDGE: u32 = 0xFF6A_6D6A;
pub const TEAL: u32 = 0xFF00_757B;
pub const GREEN: u32 = 0xFF40_D060;
pub const AMBER: u32 = 0xFFFF_B210;

/// A box on the screen.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Rect {
    pub x: u32,
    pub y: u32,
    pub w: u32,
    pub h: u32,
}

impl Rect {
    pub const fn new(x: u32, y: u32, w: u32, h: u32) -> Self {
        Rect { x, y, w, h }
    }
    pub fn holds(&self, x: u32, y: u32) -> bool {
        x >= self.x && y >= self.y && x - self.x < self.w && y - self.y < self.h
    }
}

/// Where an app draws: under the title, above the status line.
pub const AREA: Rect = Rect::new(0, 38, W, 160);

/// Leave to draw. Only [`crate::shell`] makes one, in the app's thread.
pub struct Gfx(pub(crate) ());

impl Gfx {
    pub fn fill(&mut self, r: Rect, argb: u32) {
        let (x, y) = (r.x.min(W), r.y.min(H));
        let (w, h) = (r.w.min(W - x), r.h.min(H - y));
        if w > 0 && h > 0 {
            sys::fill(x, y, w, h, argb);
        }
    }

    fn letters(&mut self, x: u32, y: u32, s: &str, room: u32, scale: u32, ink: u32) {
        // The last letter's blank column may go over the edge.
        let fit = ((room + scale) / (6 * scale)) as usize;
        let mut t = Text::<81>::new();
        for &c in s.as_bytes().iter().take(fit) {
            t.byte(c);
        }
        if !t.is_empty() {
            sys::text(x, y, t.with_nul(), scale, ink);
        }
    }

    /// Text in a box of its own, left, in the middle of its height.
    pub fn label(&mut self, r: Rect, s: &str, scale: u32, ink: u32, paper: u32) {
        self.fill(r, paper);
        let y = r.y + r.h.saturating_sub(7 * scale) / 2;
        self.letters(r.x + 4, y, s, r.w.saturating_sub(4), scale, ink);
    }

    /// The same, in the middle.
    pub fn centred(&mut self, r: Rect, s: &str, scale: u32, ink: u32, paper: u32) {
        self.fill(r, paper);
        let y = r.y + r.h.saturating_sub(7 * scale) / 2;
        let wide = (s.len() as u32 * 6 * scale).saturating_sub(scale);
        let gap = r.w.saturating_sub(wide) / 2;
        self.letters(r.x + gap, y, s, r.w - gap, scale, ink);
    }

    /// A button: a frame and its word, in the largest letters that fit.
    pub fn button(&mut self, r: Rect, s: &str, lit: bool) {
        self.fill(r, EDGE);
        let inner = Rect::new(r.x + 2, r.y + 2, r.w - 4, r.h - 4);
        let scale = if s.len() as u32 * 12 <= inner.w { 2 } else { 1 };
        self.centred(inner, s, scale, WHITE, if lit { TEAL } else { DARK });
    }
}
