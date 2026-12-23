//! The CI-V commands ShackBox never carries out and its tools never send.
//!
//! One table, [`RULES`], used two ways:
//! - by the radio side ([`crate::command::decode`]): a frame matching a rule
//!   is answered NG before anything else looks at it, whatever data follows;
//! - by the PC side ([`forbidden`], and `tools/civ_guard.py` which holds the
//!   same table, checked by a test): a ShackBox tool asks before it sends a
//!   frame, so it can never send one of these to a stock IC-705.
//!
//! Sources (facts only, our own wording; docs/PROVENANCE.md): Icom's
//! published IC-705 CI-V reference for the documented commands, and
//! sq6emm's UNDOCUMENTED_CIV.md (MIT) for the undocumented `1A D0..EF`
//! service block, in which a stock radio answers, among others, a factory
//! reset with no password (`1A D0`, `1A E1`), a service/alignment mode
//! (`1A E0`, `1A E2`), calibration and service data writes (`1A E3`,
//! `1A E5`, `1A D7`) and a service flag kept next to the region code
//! (`1A D1`). The whole block is refused, including the subs that only
//! read, so nothing in it is ever a question of which ones are safe.

use crate::command::Refused;

/// One rule: command `cmd`, and when `sub` is set the first payload byte
/// in `sub.0..=sub.1`, with at least `min_data` bytes after it. With `sub`
/// `None` every payload matches (`min_data` is then the whole payload's
/// minimum length).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Rule {
    pub cmd: u8,
    pub sub: Option<(u8, u8)>,
    pub min_data: u8,
    pub why: Refused,
    pub what: &'static str,
}

const fn r(cmd: u8, sub: Option<(u8, u8)>, min_data: u8, why: Refused, what: &'static str) -> Rule {
    Rule {
        cmd,
        sub,
        min_data,
        why,
        what,
    }
}

/// Every refused command, first match wins.
pub const RULES: &[Rule] = &[
    r(0x1A, Some((0xD0, 0xEF)), 0, Refused::Service, "stock's undocumented service block: factory reset, service/alignment mode, calibration and service data writes"),
    r(0x1A, Some((0x05, 0x05)), 3, Refused::SettingWrite, "setting writes (the transmit switch, the power cap and every other setting)"),
    r(0x1C, Some((0x00, 0x00)), 1, Refused::Ptt, "set TX/RX (PTT): keys the radio"),
    r(0x1C, Some((0x01, 0x01)), 1, Refused::Tuner, "antenna tuner / TUNE: keys the radio"),
    r(0x17, None, 0, Refused::CwSend, "send a CW message: keys the radio"),
    r(0x28, None, 0, Refused::VoiceSend, "send a voice memory: keys the radio"),
    r(0x22, Some((0x00, 0x00)), 0, Refused::DvSend, "send DV data: keys the radio"),
    r(0x16, Some((0x46, 0x46)), 1, Refused::Vox, "VOX on/off: lets audio key the radio"),
    r(0x24, Some((0x00, 0x00)), 1, Refused::TxPowerSetting, "TX output power on/off setting"),
    r(0x24, None, 0, Refused::Undocumented, "the IC-705's undocumented 24 xx yy (purpose unknown)"),
    r(0x1E, Some((0x03, 0x03)), 0, Refused::BandEdges, "user-set TX band edges (band limits)"),
];

impl Rule {
    /// Does a frame with this command and payload match?
    pub fn matches(&self, cmd: u8, payload: &[u8]) -> bool {
        if cmd != self.cmd {
            return false;
        }
        match self.sub {
            None => payload.len() >= usize::from(self.min_data),
            Some((lo, hi)) => match payload.split_first() {
                Some((s, rest)) => {
                    (lo..=hi).contains(s) && rest.len() >= usize::from(self.min_data)
                }
                None => false,
            },
        }
    }
}

/// The rule a frame falls under, if any: the radio answers it NG and a
/// ShackBox tool must not send it.
pub fn forbidden(cmd: u8, payload: &[u8]) -> Option<&'static Rule> {
    RULES.iter().find(|r| r.matches(cmd, payload))
}

/// The same check on a whole encoded frame (`FE FE to from cmd ... FD`),
/// for a tool about to write bytes to a serial port. A buffer that is not
/// one well-formed frame counts as forbidden (`Err(None)`): a tool sends
/// only frames it can account for.
pub fn check_bytes(bytes: &[u8]) -> Result<(), Option<&'static Rule>> {
    let [0xFE, 0xFE, _to, _from, cmd, rest @ ..] = bytes else {
        return Err(None);
    };
    let Some((&0xFD, payload)) = rest.split_last() else {
        return Err(None);
    };
    if payload.iter().any(|&b| (0xFC..=0xFE).contains(&b)) || (*cmd >= 0xFC && *cmd != 0xFF) {
        return Err(None);
    }
    match forbidden(*cmd, payload) {
        Some(rule) => Err(Some(rule)),
        None => Ok(()),
    }
}
