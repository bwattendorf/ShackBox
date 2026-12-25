//! The modem side of the link: the small state machine a ShackBox radio
//! runs so a hotspot host can treat it as its modem.
//!
//! It answers the host's generic commands (version, status, config, mode),
//! turns frames the radio's receivers decode into messages for the host
//! (the receive path, which is what this feature is first for), and
//! classifies the frames the host asks to transmit into [`TxEvent`]s.
//!
//! **Nothing here keys the radio.** A transmit frame is only ever turned
//! into a [`TxEvent`] that *describes* the intent; the firmware decides
//! whether to key, through its existing `tx_guard`. On top of that, the
//! modem has its own enable ([`Modem::set_tx_enabled`]) that starts **off**,
//! so transmit frames are refused until a ShackBox session turns it on; and
//! a quiet watchdog ([`Modem::tick`]) that drops out of transmit if the host
//! stops talking, so a stalled USB link cannot leave the radio keyed.

use crate::msg::{Config, DmrControl, HostCmd, ModeState, ModemMsg, NakReason, Status};

/// What a host frame means for the transmitter. The firmware reads the
/// matching [`HostCmd`] for the actual bytes to modulate; this only says
/// what kind of action was asked, and only after the modem's own enable and
/// the mode are satisfied. The firmware still gates every one through
/// `tx_guard`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TxEvent {
    /// The command does not transmit (a query, config, or a mode set).
    None,
    /// A transmit frame arrived while the modem's transmit enable was off,
    /// or the mode was not enabled: it was dropped, nothing was keyed.
    Refused,
    /// The host asked to begin transmitting in this mode.
    Start(ModeState),
    /// The host handed a voice/data frame to transmit in this mode (the
    /// bytes are in the [`HostCmd`] the caller parsed).
    Frame(ModeState),
    /// The host asked to end the transmission in this mode.
    Stop(ModeState),
    /// A calibration carrier was asked on (`true`) or off (`false`).
    Calibrate(bool),
}

/// A received frame the modem will send to the host, if its mode is enabled.
/// Returned by the `rx_*` helpers; `None` means the mode is not enabled, so
/// a real modem would not be decoding it.
pub type RxReady = Option<ModemMsg>;

/// The buffer size the modem advertises for an enabled mode in its status
/// reply, in frames. A host uses it for flow control; the exact number is
/// not critical, only that it is non-zero for an enabled mode and zero for
/// a disabled one.
pub const DEFAULT_BUFFER: u8 = 20;

/// How many [`Modem::tick`]s of host silence end a transmission by default.
/// The caller ticks at whatever rate it polls; the firmware also has its own
/// `tx_guard` time limit, which is the real ceiling.
pub const DEFAULT_QUIET_LIMIT: u32 = 500;

/// The modem's run-time state.
#[derive(Clone)]
pub struct Modem {
    /// The modes built into this modem (same bits as `Config::mode_enable`).
    built_in: u8,
    /// The current configuration.
    config: Config,
    /// The current mode.
    state: ModeState,
    /// Whether the modem is transmitting now (reported in status).
    tx_on: bool,
    /// Our own transmit enable; off until a ShackBox session turns it on.
    tx_enabled: bool,
    /// Ticks since the host was last heard from.
    quiet: u32,
    /// Ticks of silence that end a transmission.
    quiet_limit: u32,
    /// The advertised buffer size for an enabled mode.
    buffer: u8,
    /// The firmware version text sent in a Get Version reply.
    version: [u8; crate::msg::MAX_VERSION_TEXT],
    /// How many of `version` are real.
    version_len: usize,
}

impl Modem {
    /// A new modem that has `built_in` modes compiled in (bits: 0x01 D-STAR,
    /// 0x02 DMR, 0x04 YSF) and reports `version_text` for Get Version.
    /// Starts idle, with transmit **disabled**.
    pub fn new(built_in: u8, version_text: &[u8]) -> Modem {
        let mut version = [0u8; crate::msg::MAX_VERSION_TEXT];
        let n = core::cmp::min(version_text.len(), crate::msg::MAX_VERSION_TEXT);
        version[..n].copy_from_slice(&version_text[..n]);
        Modem {
            built_in: built_in & 0x07,
            config: Config {
                invert: 0,
                mode_enable: 0,
                tx_delay_ms: 0,
                init_state: ModeState::Idle,
                rx_level: 128,
                tx_level: 128,
            },
            state: ModeState::Idle,
            tx_on: false,
            tx_enabled: false,
            quiet: 0,
            quiet_limit: DEFAULT_QUIET_LIMIT,
            buffer: DEFAULT_BUFFER,
            version,
            version_len: n,
        }
    }

    /// Turn the modem's own transmit enable on or off. Off at construction;
    /// a fresh start must set it on deliberately before any host frame can
    /// become transmit intent. Turning it off also drops any current
    /// transmission.
    pub fn set_tx_enabled(&mut self, on: bool) {
        self.tx_enabled = on;
        if !on {
            self.tx_on = false;
        }
    }

    /// Whether the modem's transmit enable is on.
    pub fn tx_enabled(&self) -> bool {
        self.tx_enabled
    }

    /// Set how many quiet ticks end a transmission (the USB-went-quiet
    /// watchdog).
    pub fn set_quiet_limit(&mut self, ticks: u32) {
        self.quiet_limit = ticks.max(1);
    }

    /// The modem's current mode.
    pub fn state(&self) -> ModeState {
        self.state
    }

    /// Whether the modem is transmitting now.
    pub fn is_transmitting(&self) -> bool {
        self.tx_on
    }

    /// Whether `mode` is built in and enabled.
    pub fn mode_enabled(&self, mode: ModeState) -> bool {
        let bit = match mode {
            ModeState::DStar => 0x01,
            ModeState::Dmr => 0x02,
            ModeState::Ysf => 0x04,
            ModeState::Idle | ModeState::Calibration => return true,
        };
        self.built_in & bit != 0 && self.config.mode_enable & bit != 0
    }

    /// The current status, for a Get Status reply.
    pub fn status(&self) -> Status {
        let enabled = self.built_in & self.config.mode_enable;
        let buf = |bit: u8| if enabled & bit != 0 { self.buffer } else { 0 };
        Status {
            enabled_modes: enabled,
            state: self.state,
            flags: if self.tx_on { 0x01 } else { 0x00 },
            dstar_buf: buf(0x01),
            dmr_slot1_buf: buf(0x02),
            dmr_slot2_buf: buf(0x02),
            ysf_buf: buf(0x04),
        }
    }

    /// A Get Version reply for this modem.
    pub fn version_reply(&self) -> ModemMsg {
        ModemMsg::version(&self.version[..self.version_len])
    }

    /// Advance the quiet watchdog by one tick. If the host has been silent
    /// for the quiet limit while transmitting, the transmission ends and a
    /// [`TxEvent::Stop`] is returned so the firmware unkeys.
    pub fn tick(&mut self) -> TxEvent {
        self.quiet = self.quiet.saturating_add(1);
        if self.tx_on && self.quiet >= self.quiet_limit {
            self.tx_on = false;
            return TxEvent::Stop(self.state);
        }
        TxEvent::None
    }

    /// Handle one parsed host command. Returns an optional reply to send
    /// back to the host, and what it means for the transmitter. Resets the
    /// quiet watchdog, because the host was just heard from.
    pub fn on_host(&mut self, cmd: &HostCmd) -> (Option<ModemMsg>, TxEvent) {
        self.quiet = 0;
        match cmd {
            HostCmd::GetVersion => (Some(self.version_reply()), TxEvent::None),
            HostCmd::GetStatus => (Some(ModemMsg::Status(self.status())), TxEvent::None),
            HostCmd::SetConfig(c) => {
                self.config = *c;
                self.state = c.init_state;
                // Leaving a transmitting mode by reconfiguring stops TX.
                self.tx_on = false;
                (Some(ModemMsg::Ack(crate::msg::SET_CONFIG)), TxEvent::None)
            }
            HostCmd::SetMode(m) => {
                self.state = *m;
                if *m == ModeState::Idle {
                    self.tx_on = false;
                }
                (Some(ModemMsg::Ack(crate::msg::SET_MODE)), TxEvent::None)
            }
            HostCmd::CalTx(on) => {
                if *on {
                    if !self.tx_enabled {
                        return (None, TxEvent::Refused);
                    }
                    self.state = ModeState::Calibration;
                    self.tx_on = true;
                } else {
                    self.tx_on = false;
                }
                (None, TxEvent::Calibrate(*on))
            }
            HostCmd::DStarHeader(_) | HostCmd::DStarData(_) => self.tx_frame(ModeState::DStar),
            HostCmd::DStarEot => self.tx_stop(ModeState::DStar),
            HostCmd::DmrTxStart => self.tx_start(ModeState::Dmr),
            HostCmd::DmrData { .. } | HostCmd::DmrCachShortLc(_) | HostCmd::DmrIdle(_) => {
                self.tx_frame(ModeState::Dmr)
            }
            HostCmd::DmrSetEot(_) => self.tx_stop(ModeState::Dmr),
            HostCmd::YsfData(_) => self.tx_frame(ModeState::Ysf),
            HostCmd::YsfSetEot => self.tx_stop(ModeState::Ysf),
        }
    }

    /// Common handling for a transmit data/voice frame in `mode`.
    fn tx_frame(&mut self, mode: ModeState) -> (Option<ModemMsg>, TxEvent) {
        if !self.mode_enabled(mode) {
            return (
                Some(ModemMsg::Nak {
                    cmd: self.cmd_of(mode),
                    reason: NakReason::WrongMode.value(),
                }),
                TxEvent::Refused,
            );
        }
        if !self.tx_enabled {
            return (None, TxEvent::Refused);
        }
        // Any data for transmitting sets the mode (the specification's rule).
        self.state = mode;
        self.tx_on = true;
        (None, TxEvent::Frame(mode))
    }

    /// Common handling for a DMR transmit start.
    fn tx_start(&mut self, mode: ModeState) -> (Option<ModemMsg>, TxEvent) {
        if !self.mode_enabled(mode) {
            return (
                Some(ModemMsg::Nak {
                    cmd: self.cmd_of(mode),
                    reason: NakReason::WrongMode.value(),
                }),
                TxEvent::Refused,
            );
        }
        if !self.tx_enabled {
            return (None, TxEvent::Refused);
        }
        self.state = mode;
        self.tx_on = true;
        (None, TxEvent::Start(mode))
    }

    /// Common handling for an end-of-transmission in `mode`.
    fn tx_stop(&mut self, mode: ModeState) -> (Option<ModemMsg>, TxEvent) {
        self.tx_on = false;
        (None, TxEvent::Stop(mode))
    }

    fn cmd_of(&self, mode: ModeState) -> u8 {
        match mode {
            ModeState::DStar => crate::msg::DSTAR_DATA,
            ModeState::Dmr => crate::msg::DMR_DATA,
            ModeState::Ysf => crate::msg::YSF_DATA,
            ModeState::Idle | ModeState::Calibration => 0,
        }
    }

    // ---- Receive path: the radio decoded a frame, send it to the host ----

    /// A received D-STAR header, as a message for the host (or `None` if
    /// D-STAR is not enabled).
    pub fn rx_dstar_header(&self, header: &[u8; 41]) -> RxReady {
        self.rx_gate(ModeState::DStar, ModemMsg::DStarHeader(*header))
    }

    /// A received D-STAR voice/data frame.
    pub fn rx_dstar_data(&self, data: &[u8; 12]) -> RxReady {
        self.rx_gate(ModeState::DStar, ModemMsg::DStarData(*data))
    }

    /// A received D-STAR end of transmission.
    pub fn rx_dstar_eot(&self) -> RxReady {
        self.rx_gate(ModeState::DStar, ModemMsg::DStarEot)
    }

    /// A lost D-STAR transmission.
    pub fn rx_dstar_lost(&self) -> RxReady {
        self.rx_gate(ModeState::DStar, ModemMsg::DStarLost)
    }

    /// A received DMR burst on a slot.
    pub fn rx_dmr(&self, control: DmrControl, data: &[u8; 33]) -> RxReady {
        self.rx_gate(
            ModeState::Dmr,
            ModemMsg::DmrData {
                control,
                data: *data,
            },
        )
    }

    /// A lost DMR transmission on a slot.
    pub fn rx_dmr_lost(&self, control: DmrControl) -> RxReady {
        self.rx_gate(ModeState::Dmr, ModemMsg::DmrLost(control))
    }

    /// A received System Fusion frame.
    pub fn rx_ysf(&self, data: &[u8; 120]) -> RxReady {
        self.rx_gate(ModeState::Ysf, ModemMsg::YsfData(*data))
    }

    /// A lost System Fusion transmission.
    pub fn rx_ysf_lost(&self) -> RxReady {
        self.rx_gate(ModeState::Ysf, ModemMsg::YsfLost)
    }

    fn rx_gate(&self, mode: ModeState, msg: ModemMsg) -> RxReady {
        if self.mode_enabled(mode) {
            Some(msg)
        } else {
            None
        }
    }
}
