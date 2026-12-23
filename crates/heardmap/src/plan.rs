//! When the firmware may send the next query, so we stay inside each
//! site's published rate limit.
//!
//! PSKReporter asks that the same data be retrieved no more than once
//! every five minutes ([`PSK_MIN_INTERVAL_S`]). wspr.live allows 20
//! requests a minute, so a much shorter spacing is fine
//! ([`WSPR_MIN_INTERVAL_S`] is a polite default, not a hard floor). The
//! planner only tracks times; it sends nothing itself.

/// PSKReporter: at least five minutes between queries (its request).
pub const PSK_MIN_INTERVAL_S: u32 = 300;

/// wspr.live: a polite default spacing. Its stated limit is 20 requests a
/// minute, so this is well inside it.
pub const WSPR_MIN_INTERVAL_S: u32 = 60;

/// The source of a query, with its own minimum spacing.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Source {
    WsprLive,
    PskReporter,
}

impl Source {
    /// The minimum seconds between queries to this source.
    pub fn min_interval_s(self) -> u32 {
        match self {
            Source::WsprLive => WSPR_MIN_INTERVAL_S,
            Source::PskReporter => PSK_MIN_INTERVAL_S,
        }
    }
}

/// Remembers when each source was last queried and says when the next is
/// allowed. Times are the caller's UTC seconds (any monotonic second clock
/// works); a never-queried source is allowed at once.
#[derive(Clone, Copy, Debug)]
pub struct Planner {
    last_wspr: Option<i64>,
    last_psk: Option<i64>,
}

impl Default for Planner {
    fn default() -> Self {
        Planner::new()
    }
}

impl Planner {
    pub fn new() -> Planner {
        Planner {
            last_wspr: None,
            last_psk: None,
        }
    }

    fn last(&self, src: Source) -> Option<i64> {
        match src {
            Source::WsprLive => self.last_wspr,
            Source::PskReporter => self.last_psk,
        }
    }

    /// True if a query to `src` is allowed at `now`.
    pub fn due(&self, src: Source, now: i64) -> bool {
        match self.last(src) {
            None => true,
            Some(t) => now.saturating_sub(t) >= i64::from(src.min_interval_s()),
        }
    }

    /// Seconds until a query to `src` is allowed (0 if due now).
    pub fn wait_s(&self, src: Source, now: i64) -> u32 {
        match self.last(src) {
            None => 0,
            Some(t) => {
                let ready = t.saturating_add(i64::from(src.min_interval_s()));
                let left = ready.saturating_sub(now);
                if left <= 0 {
                    0
                } else {
                    u32::try_from(left).unwrap_or(u32::MAX)
                }
            }
        }
    }

    /// Record that `src` was just queried at `now`.
    pub fn mark(&mut self, src: Source, now: i64) {
        match src {
            Source::WsprLive => self.last_wspr = Some(now),
            Source::PskReporter => self.last_psk = Some(now),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn first_query_is_due() {
        let p = Planner::new();
        assert!(p.due(Source::PskReporter, 0));
        assert!(p.due(Source::WsprLive, 0));
    }

    #[test]
    fn pskreporter_five_minute_limit() {
        let mut p = Planner::new();
        p.mark(Source::PskReporter, 1000);
        assert!(!p.due(Source::PskReporter, 1000));
        assert!(!p.due(Source::PskReporter, 1000 + 299));
        assert_eq!(p.wait_s(Source::PskReporter, 1000 + 299), 1);
        assert!(p.due(Source::PskReporter, 1000 + 300));
        assert_eq!(p.wait_s(Source::PskReporter, 1000 + 300), 0);
        assert_eq!(PSK_MIN_INTERVAL_S, 300);
    }

    #[test]
    fn sources_are_independent() {
        let mut p = Planner::new();
        p.mark(Source::PskReporter, 1000);
        // wspr.live is untouched, so still due.
        assert!(p.due(Source::WsprLive, 1000));
    }

    #[test]
    fn wspr_spacing() {
        let mut p = Planner::new();
        p.mark(Source::WsprLive, 0);
        assert!(!p.due(Source::WsprLive, 59));
        assert!(p.due(Source::WsprLive, 60));
    }
}
