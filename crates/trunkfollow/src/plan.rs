//! A channel-plan resolver: a logical channel number from the control
//! channel to an RF receive (downlink) frequency in Hz.
//!
//! DMR Tier III and NXDN control channels name a call's channel by a number,
//! not a frequency. The relationship is a per-system band plan. On DMR the
//! over-the-air channel/frequency announcement is not reliably documented, and
//! NXDN gives none, so the operator supplies the plan in the scanner's own
//! file. Two shapes are supported and may be combined: a linear plan
//! (`base + (channel - offset) * spacing`) and a small exact table for the
//! odd channels a linear plan misses. The table is tried first.
//!
//! All arithmetic is checked: an out-of-range result is `None` (the follower
//! reports "no plan" and does not tune), never a panic or a wrong frequency.

/// Exact (channel, frequency) entries kept.
pub const MAX_TABLE: usize = 16;

/// A channel-to-frequency plan.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Plan {
    linear: Option<Linear>,
    table: [(u32, u32); MAX_TABLE],
    n_table: usize,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct Linear {
    base_hz: u32,
    spacing_hz: u32,
    offset: u32,
}

impl Default for Plan {
    fn default() -> Self {
        Self::new()
    }
}

impl Plan {
    /// An empty plan: every channel resolves to `None` until one is set.
    pub const fn new() -> Self {
        Self {
            linear: None,
            table: [(0, 0); MAX_TABLE],
            n_table: 0,
        }
    }

    /// Set the linear part: `base_hz` is the frequency of channel `offset`,
    /// and each step of one channel adds `spacing_hz`. `spacing_hz` of 0
    /// clears the linear part (so only the table is used). Returns false if
    /// `base_hz` is 0 (nothing is set).
    pub fn set_linear(&mut self, base_hz: u32, spacing_hz: u32, offset: u32) -> bool {
        if base_hz == 0 {
            return false;
        }
        self.linear = if spacing_hz == 0 {
            None
        } else {
            Some(Linear {
                base_hz,
                spacing_hz,
                offset,
            })
        };
        true
    }

    /// Add an exact channel-frequency entry (tried before the linear part).
    /// False if the table is full or `freq_hz` is 0.
    pub fn add_entry(&mut self, channel: u32, freq_hz: u32) -> bool {
        if freq_hz == 0 {
            return false;
        }
        if let Some(e) = self
            .table
            .iter_mut()
            .take(self.n_table)
            .find(|e| e.0 == channel)
        {
            e.1 = freq_hz;
            return true;
        }
        match self.table.get_mut(self.n_table) {
            Some(e) => {
                *e = (channel, freq_hz);
                self.n_table += 1;
                true
            }
            None => false,
        }
    }

    /// Clear everything.
    pub fn clear(&mut self) {
        self.linear = None;
        self.n_table = 0;
    }

    /// True when at least one of the table or the linear part is set.
    pub fn is_set(&self) -> bool {
        self.linear.is_some() || self.n_table > 0
    }

    /// Resolve a channel number to a frequency in Hz, or `None` when no part
    /// of the plan places it (or the result would be out of the u32 Hz range,
    /// which covers through 4.29 GHz, past any band this radio reaches).
    pub fn freq(&self, channel: u32) -> Option<u32> {
        if let Some(e) = self
            .table
            .iter()
            .take(self.n_table)
            .find(|e| e.0 == channel)
        {
            return Some(e.1);
        }
        let l = self.linear?;
        // base + (channel - offset) * spacing, checked both ways.
        if channel >= l.offset {
            let steps = channel - l.offset;
            let add = steps.checked_mul(l.spacing_hz)?;
            l.base_hz.checked_add(add)
        } else {
            let steps = l.offset - channel;
            let sub = steps.checked_mul(l.spacing_hz)?;
            l.base_hz.checked_sub(sub)
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn linear_both_directions() {
        let mut p = Plan::new();
        assert!(p.set_linear(451_000_000, 25_000, 1));
        assert_eq!(p.freq(1), Some(451_000_000));
        assert_eq!(p.freq(5), Some(451_100_000));
        assert_eq!(p.freq(0), Some(450_975_000)); // one below offset
    }

    #[test]
    fn table_wins_and_overrides() {
        let mut p = Plan::new();
        assert!(p.set_linear(451_000_000, 25_000, 1));
        assert!(p.add_entry(5, 460_000_000)); // odd channel
        assert_eq!(p.freq(5), Some(460_000_000));
        assert_eq!(p.freq(6), Some(451_125_000));
        assert!(p.add_entry(5, 461_000_000)); // overwrite
        assert_eq!(p.freq(5), Some(461_000_000));
    }

    #[test]
    fn empty_and_unset_are_none() {
        let p = Plan::new();
        assert!(!p.is_set());
        assert_eq!(p.freq(1), None);
        let mut q = Plan::new();
        assert!(q.add_entry(3, 145_000_000));
        assert!(q.is_set());
        assert_eq!(q.freq(4), None); // not in table, no linear
    }

    #[test]
    fn overflow_is_none_not_panic() {
        let mut p = Plan::new();
        assert!(p.set_linear(4_200_000_000, 1_000_000, 0));
        assert_eq!(p.freq(1000), None); // would exceed u32
    }

    #[test]
    fn table_full_refuses() {
        let mut p = Plan::new();
        for i in 0..MAX_TABLE as u32 {
            assert!(p.add_entry(i, 145_000_000 + i));
        }
        assert!(!p.add_entry(99, 146_000_000));
    }

    #[test]
    fn zero_base_or_freq_refused() {
        let mut p = Plan::new();
        assert!(!p.set_linear(0, 25_000, 1));
        assert!(!p.add_entry(1, 0));
    }
}
