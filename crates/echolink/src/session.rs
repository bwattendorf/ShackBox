//! The EchoLink session state machine: our own logic, no network, no RF.
//!
//! EchoLink on ShackBox is the operator's **microphone and speaker** talking
//! to one EchoLink station or conference over Wi-Fi — the Network-Terminal
//! pattern. Nothing here keys the radio, and there is **no link to any
//! other voice network and no cross-mode** (EchoLink's access policy item 4
//! forbids interconnecting it with other VoIP systems; see
//! `docs/ECHOLINK_RESEARCH.md`). The firmware owns the sockets, the clock,
//! the GSM codec and the mic/speaker; this machine says what to do next.
//!
//! It is **off by default** and refuses to connect until the operator turns
//! it on (a ready [`crate::config::Config`] plus an [`Event::Enable`]). The
//! link is half duplex: only one side talks at a time, so the operator's
//! talk request is refused while the far end is talking, and a talk timeout
//! ends a too-long transmission.

/// Where the session is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum State {
    /// Off: not enabled, nothing open. The default.
    Off,
    /// Logged in to the directory, idle, not in a QSO.
    Idle,
    /// A connect is in progress (waiting for the peer to accept).
    Connecting,
    /// In a QSO with one station/conference.
    InCall,
    /// Tearing the QSO down (BYE sent, waiting to settle).
    Closing,
}

/// Who currently holds the (half-duplex) channel.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Talker {
    /// Nobody is transmitting.
    Nobody,
    /// The operator is transmitting (mic -> network).
    Local,
    /// The far end is transmitting (network -> speaker).
    Remote,
}

/// Something that happened, fed in by the firmware or the operator.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Event {
    /// The operator turned EchoLink on (the config is ready).
    Enable,
    /// The operator turned EchoLink off.
    Disable,
    /// The firmware logged in to the directory.
    LoggedIn,
    /// The operator asked to connect to a node (only from [`State::Idle`]).
    Connect,
    /// The far end accepted the connection.
    PeerAccepted,
    /// The operator asked to end the QSO.
    Disconnect,
    /// A BYE / end-of-link arrived from the far end.
    PeerBye,
    /// The operator pressed talk.
    PttDown,
    /// The operator released talk.
    PttUp,
    /// A voice packet arrived from the far end (resets the remote-idle
    /// timer; marks the far end as talking).
    RxAudio,
    /// The millisecond clock advanced to this value.
    Tick(u32),
}

/// What the firmware should do as a result of an [`Event`]. One per event.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Action {
    /// Nothing to do.
    None,
    /// Open and log in to the directory server.
    Login,
    /// Set up the audio session to the chosen node.
    OpenCall,
    /// Start sending microphone audio to the network (NOT RF).
    StartTx,
    /// Stop sending microphone audio and signal end of transmission.
    StopTx,
    /// Send BYE and tear the session down.
    SendBye,
    /// The request was refused (and why).
    Refused(Refusal),
}

/// Why an [`Action::Refused`] happened.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Refusal {
    /// EchoLink is off.
    Off,
    /// Not in a state where this makes sense (e.g. connect while in a call).
    WrongState,
    /// The far end is talking; half duplex, so wait your turn.
    BusyReceiving,
}

/// Tuning for the timers, all in milliseconds.
#[derive(Debug, Clone, Copy)]
pub struct Timing {
    /// Longest single local transmission before talk timeout ends it.
    pub talk_timeout_ms: u32,
    /// How long after the last far-end packet the remote talker is dropped.
    pub rx_idle_ms: u32,
    /// How long a connect may take before it is given up.
    pub connect_ms: u32,
}

impl Default for Timing {
    fn default() -> Self {
        Timing {
            // The Network-Terminal talk limit is a few minutes; keep an
            // operator transmission to two.
            talk_timeout_ms: 120_000,
            // A transmission is a burst of 20 ms frames; 1.2 s of silence
            // ends the far-end over.
            rx_idle_ms: 1_200,
            connect_ms: 10_000,
        }
    }
}

/// The session.
#[derive(Debug, Clone)]
pub struct Session {
    state: State,
    talker: Talker,
    timing: Timing,
    now: u32,
    /// When the current local transmission started (for the talk timeout).
    tx_started: u32,
    /// When the last far-end packet arrived (for the remote-idle drop).
    last_rx: u32,
    /// When the connect began (for the connect timeout).
    connect_started: u32,
}

impl Session {
    /// A fresh session: off, nobody talking.
    pub fn new(timing: Timing) -> Self {
        Session {
            state: State::Off,
            talker: Talker::Nobody,
            timing,
            now: 0,
            tx_started: 0,
            last_rx: 0,
            connect_started: 0,
        }
    }

    /// The current state.
    pub fn state(&self) -> State {
        self.state
    }
    /// Who holds the channel.
    pub fn talker(&self) -> Talker {
        self.talker
    }
    /// Whether the operator's mic audio should be flowing to the network.
    pub fn transmitting(&self) -> bool {
        self.state == State::InCall && self.talker == Talker::Local
    }

    /// Feed an event; get the single action to take.
    pub fn on(&mut self, ev: Event) -> Action {
        match ev {
            Event::Tick(t) => {
                self.now = t;
                return self.tick();
            }
            Event::RxAudio => {
                self.last_rx = self.now;
                // Half duplex: the far end holds the channel while it sends,
                // but not over our own transmission.
                if self.state == State::InCall && self.talker != Talker::Local {
                    self.talker = Talker::Remote;
                }
                return Action::None;
            }
            _ => {}
        }

        match (self.state, ev) {
            // Enable / disable.
            (State::Off, Event::Enable) => {
                self.state = State::Idle;
                self.connect_started = self.now;
                Action::Login
            }
            (_, Event::Disable) => {
                let was_call = matches!(self.state, State::Connecting | State::InCall);
                self.state = State::Off;
                self.talker = Talker::Nobody;
                if was_call {
                    Action::SendBye
                } else {
                    Action::None
                }
            }
            (_, Event::Enable) => Action::None,

            (State::Off, _) => Action::Refused(Refusal::Off),

            (State::Idle, Event::LoggedIn) => Action::None,
            (State::Idle, Event::Connect) => {
                self.state = State::Connecting;
                self.connect_started = self.now;
                Action::OpenCall
            }
            (State::Connecting, Event::PeerAccepted) => {
                self.state = State::InCall;
                self.talker = Talker::Nobody;
                self.last_rx = self.now;
                Action::None
            }
            (State::Connecting, Event::Disconnect) | (State::Connecting, Event::PeerBye) => {
                self.state = State::Idle;
                self.talker = Talker::Nobody;
                Action::SendBye
            }

            (State::InCall, Event::PttDown) => {
                if self.talker == Talker::Remote {
                    Action::Refused(Refusal::BusyReceiving)
                } else {
                    self.talker = Talker::Local;
                    self.tx_started = self.now;
                    Action::StartTx
                }
            }
            (State::InCall, Event::PttUp) => {
                if self.talker == Talker::Local {
                    self.talker = Talker::Nobody;
                    Action::StopTx
                } else {
                    Action::None
                }
            }
            (State::InCall, Event::Disconnect) => {
                self.state = State::Closing;
                self.talker = Talker::Nobody;
                Action::SendBye
            }
            (State::InCall, Event::PeerBye) => {
                self.state = State::Idle;
                self.talker = Talker::Nobody;
                Action::None
            }
            (State::Closing, Event::PeerBye) => {
                self.state = State::Idle;
                Action::None
            }

            // Connect only from Idle; anything else that asked is wrong.
            (_, Event::Connect) => Action::Refused(Refusal::WrongState),
            _ => Action::None,
        }
    }

    fn tick(&mut self) -> Action {
        match self.state {
            State::InCall => {
                // Talk timeout on a too-long local transmission.
                if self.talker == Talker::Local
                    && self.now.wrapping_sub(self.tx_started) >= self.timing.talk_timeout_ms
                {
                    self.talker = Talker::Nobody;
                    return Action::StopTx;
                }
                // Far end went quiet: release the channel.
                if self.talker == Talker::Remote
                    && self.now.wrapping_sub(self.last_rx) >= self.timing.rx_idle_ms
                {
                    self.talker = Talker::Nobody;
                }
                Action::None
            }
            State::Connecting => {
                if self.now.wrapping_sub(self.connect_started) >= self.timing.connect_ms {
                    self.state = State::Idle;
                    self.talker = Talker::Nobody;
                    return Action::SendBye;
                }
                Action::None
            }
            _ => Action::None,
        }
    }
}
