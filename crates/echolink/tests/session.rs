//! The half-duplex session state machine.

use echolink::session::{Action, Event, Refusal, Session, State, Talker, Timing};

fn new() -> Session {
    Session::new(Timing::default())
}

#[test]
fn off_by_default_and_refuses_until_enabled() {
    let mut s = new();
    assert_eq!(s.state(), State::Off);
    assert!(!s.transmitting());
    // Any action-bearing request before Enable is refused as off.
    assert_eq!(s.on(Event::Connect), Action::Refused(Refusal::Off));
    assert_eq!(s.on(Event::PttDown), Action::Refused(Refusal::Off));
    assert_eq!(s.state(), State::Off);
}

#[test]
fn enable_logs_in_then_connect_flow() {
    let mut s = new();
    assert_eq!(s.on(Event::Enable), Action::Login);
    assert_eq!(s.state(), State::Idle);
    assert_eq!(s.on(Event::LoggedIn), Action::None);
    assert_eq!(s.on(Event::Connect), Action::OpenCall);
    assert_eq!(s.state(), State::Connecting);
    assert_eq!(s.on(Event::PeerAccepted), Action::None);
    assert_eq!(s.state(), State::InCall);
    assert_eq!(s.talker(), Talker::Nobody);
}

#[test]
fn connect_only_from_idle() {
    let mut s = new();
    s.on(Event::Enable);
    s.on(Event::Connect);
    s.on(Event::PeerAccepted);
    // Already in a call: another Connect is a wrong-state refusal.
    assert_eq!(s.on(Event::Connect), Action::Refused(Refusal::WrongState));
}

#[test]
fn ptt_starts_and_stops_tx() {
    let mut s = new();
    s.on(Event::Enable);
    s.on(Event::Connect);
    s.on(Event::PeerAccepted);
    assert_eq!(s.on(Event::PttDown), Action::StartTx);
    assert!(s.transmitting());
    assert_eq!(s.talker(), Talker::Local);
    assert_eq!(s.on(Event::PttUp), Action::StopTx);
    assert!(!s.transmitting());
    assert_eq!(s.talker(), Talker::Nobody);
}

#[test]
fn half_duplex_refuses_ptt_while_receiving() {
    let mut s = new();
    s.on(Event::Enable);
    s.on(Event::Connect);
    s.on(Event::PeerAccepted);
    s.on(Event::Tick(1000));
    // Far end starts talking.
    s.on(Event::RxAudio);
    assert_eq!(s.talker(), Talker::Remote);
    assert_eq!(
        s.on(Event::PttDown),
        Action::Refused(Refusal::BusyReceiving)
    );
    assert!(!s.transmitting());
}

#[test]
fn remote_releases_after_idle_then_ptt_allowed() {
    let mut s = new();
    s.on(Event::Enable);
    s.on(Event::Connect);
    s.on(Event::PeerAccepted);
    s.on(Event::Tick(1000));
    s.on(Event::RxAudio);
    assert_eq!(s.talker(), Talker::Remote);
    // No audio for longer than rx_idle_ms: the channel frees on a tick.
    s.on(Event::Tick(1000 + 2000));
    assert_eq!(s.talker(), Talker::Nobody);
    assert_eq!(s.on(Event::PttDown), Action::StartTx);
}

#[test]
fn talk_timeout_stops_a_too_long_transmission() {
    let mut s = new();
    s.on(Event::Enable);
    s.on(Event::Connect);
    s.on(Event::PeerAccepted);
    s.on(Event::Tick(0));
    assert_eq!(s.on(Event::PttDown), Action::StartTx);
    // Just under the limit: still transmitting.
    assert_eq!(s.on(Event::Tick(119_000)), Action::None);
    assert!(s.transmitting());
    // Past the 120 s limit: forced stop.
    assert_eq!(s.on(Event::Tick(120_000)), Action::StopTx);
    assert!(!s.transmitting());
}

#[test]
fn disconnect_sends_bye_and_goes_idle_on_peer_bye() {
    let mut s = new();
    s.on(Event::Enable);
    s.on(Event::Connect);
    s.on(Event::PeerAccepted);
    assert_eq!(s.on(Event::Disconnect), Action::SendBye);
    assert_eq!(s.state(), State::Closing);
    assert_eq!(s.on(Event::PeerBye), Action::None);
    assert_eq!(s.state(), State::Idle);
}

#[test]
fn peer_bye_in_call_returns_to_idle() {
    let mut s = new();
    s.on(Event::Enable);
    s.on(Event::Connect);
    s.on(Event::PeerAccepted);
    s.on(Event::PttDown);
    assert_eq!(s.on(Event::PeerBye), Action::None);
    assert_eq!(s.state(), State::Idle);
    assert_eq!(s.talker(), Talker::Nobody);
}

#[test]
fn disable_from_call_sends_bye_and_turns_off() {
    let mut s = new();
    s.on(Event::Enable);
    s.on(Event::Connect);
    s.on(Event::PeerAccepted);
    assert_eq!(s.on(Event::Disable), Action::SendBye);
    assert_eq!(s.state(), State::Off);
    // After off, nothing transmits and requests are refused.
    assert_eq!(s.on(Event::PttDown), Action::Refused(Refusal::Off));
}

#[test]
fn disable_while_idle_is_quiet() {
    let mut s = new();
    s.on(Event::Enable);
    assert_eq!(s.on(Event::Disable), Action::None);
    assert_eq!(s.state(), State::Off);
}

#[test]
fn connect_times_out() {
    let mut s = new();
    s.on(Event::Enable);
    s.on(Event::Tick(0));
    s.on(Event::Connect);
    assert_eq!(s.on(Event::Tick(10_000)), Action::SendBye);
    assert_eq!(s.state(), State::Idle);
}

#[test]
fn rx_audio_before_a_call_does_nothing() {
    // Audio arriving while not in a call must not make anyone the talker.
    let mut s = new();
    s.on(Event::Enable);
    assert_eq!(s.on(Event::RxAudio), Action::None);
    assert_eq!(s.talker(), Talker::Nobody);
}
