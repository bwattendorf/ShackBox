//! The talk with the board, one question at a time, and what the screen shows.

use crate::frame::{Out, Reader};
use crate::msg::{self, Contact, Key, Received, Reply};
use crate::{Text, NAME_MAX, TEXT_MAX};

pub const CHANNELS: usize = 40;
pub const NODES: usize = 100;
pub const MESSAGES: usize = 50;
/// A question unanswered this long: the link is given up.
pub const ANSWER_MS: u32 = 5000;
/// How often messages are asked for without a notice.
pub const POLL_MS: u32 = 60_000;

pub type Channel = Text<NAME_MAX>;
pub type Node = Contact;

/// Where a text goes.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Target {
    Channel(u8),
    Node(Key),
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Message {
    /// Ours (sent from here), or received.
    pub mine: bool,
    pub with: Target,
    pub snr4: Option<i8>,
    pub time: u32,
    pub text: Text<{ crate::TEXT_KEEP }>,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Link {
    Off,
    /// Reading the board's name, channels and nodes.
    Starting,
    Ready,
    /// To be closed by the caller: no answer, or no MeshCore board.
    NoAnswer,
    NotMeshCore,
}

/// The last text we sent.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum SendState {
    None,
    /// Waits for its turn, or for the board's answer.
    Queued,
    /// The board has it; nobody confirms a channel's text.
    Sent,
    /// The other node confirmed it.
    Confirmed,
    /// Refused by the board, with its error code.
    Refused(u8),
    /// The link went before the board answered: it may have gone out or not.
    /// Never sent again by itself.
    Unsure,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Ask {
    Device,
    Start,
    Time,
    Channel(u8),
    Contacts,
    Next,
    Send,
}

pub struct Client {
    pub link: Link,
    pub name: Text<NAME_MAX>,
    pub khz: u32,
    pub send: SendState,
    /// Counts what changed, for the screen.
    pub changes: u32,
    channels: [Channel; CHANNELS],
    n_channels: u8,
    nodes: [Node; NODES],
    n_nodes: usize,
    messages: [Message; MESSAGES],
    n_messages: usize,
    asked: Option<Ask>,
    asked_at: u32,
    todo: Option<Ask>,
    fetch: bool,
    fetched_at: u32,
    time: u32,
    text: Option<(Target, u32, Text<TEXT_MAX>)>,
    ack: u32,
    rx: Reader,
    out: Out,
}

const NO_NODE: Node = Contact {
    key: [0; 6],
    kind: 0,
    name: Text::EMPTY,
    advert: 0,
    lat: 0,
    lon: 0,
};
const NO_MESSAGE: Message = Message {
    mine: false,
    with: Target::Channel(0),
    snr4: None,
    time: 0,
    text: Text::EMPTY,
};

impl Default for Client {
    fn default() -> Client {
        Client::new()
    }
}

impl Client {
    pub const fn new() -> Client {
        Client {
            link: Link::Off,
            name: Text::EMPTY,
            khz: 0,
            send: SendState::None,
            changes: 0,
            channels: [Text::EMPTY; CHANNELS],
            n_channels: 0,
            nodes: [NO_NODE; NODES],
            n_nodes: 0,
            messages: [NO_MESSAGE; MESSAGES],
            n_messages: 0,
            asked: None,
            asked_at: 0,
            todo: None,
            fetch: false,
            fetched_at: 0,
            time: 0,
            text: None,
            ack: 0,
            rx: Reader::new(),
            out: Out::new(),
        }
    }

    /// The socket is through. @unix: the time now, 0 if the radio does not
    /// know it (the board's clock is then left alone). Messages are kept.
    pub fn connected(&mut self, now: u32, unix: u32) {
        self.closed();
        self.link = Link::Starting;
        self.time = unix;
        self.n_channels = 0;
        self.n_nodes = 0;
        self.todo = Some(Ask::Device);
        self.fetched_at = now;
    }

    /// The socket is gone, or is to go.
    pub fn closed(&mut self) {
        if self.send == SendState::Queued {
            // not handed over yet: surely not sent; asked and unanswered: who knows
            self.send = if self.asked == Some(Ask::Send) {
                SendState::Unsure
            } else {
                SendState::None
            };
        }
        self.text = None;
        self.asked = None;
        self.todo = None;
        self.fetch = false;
        self.rx = Reader::new();
        self.link = Link::Off;
        self.changes += 1;
    }

    pub fn channels(&self) -> &[Channel] {
        &self.channels[..usize::from(self.n_channels)]
    }

    pub fn nodes(&self) -> &[Node] {
        &self.nodes[..self.n_nodes]
    }

    /// Oldest first.
    pub fn messages(&self) -> &[Message] {
        &self.messages[..self.n_messages]
    }

    /// A message kept from an earlier run, the oldest first.
    pub fn restore(&mut self, m: Message) {
        self.add(m);
    }

    /// The messages forgotten.
    pub fn clear(&mut self) {
        self.n_messages = 0;
        self.changes += 1;
    }

    pub fn node(&self, key: &Key) -> Option<&Node> {
        self.nodes().iter().find(|n| n.key == *key)
    }

    /// The operator's text; false: not ready, one is still under way, empty,
    /// too long, or no such channel. @unix: the time now, 0 unknown (refused:
    /// the mesh drops texts with an old time).
    pub fn send(&mut self, to: Target, text: &str, unix: u32) -> bool {
        let t = Text::from_wire(text.as_bytes());
        let known = match to {
            Target::Channel(c) => self
                .channels()
                .get(usize::from(c))
                .is_some_and(|c| !c.is_empty()),
            Target::Node(k) => self.node(&k).is_some(),
        };
        if self.link != Link::Ready || self.send == SendState::Queued || !known || unix == 0 {
            return false;
        }
        if text.trim().is_empty() || t.as_str().len() != text.len() {
            return false;
        }
        self.text = Some((to, unix, t));
        self.send = SendState::Queued;
        self.changes += 1;
        true
    }

    fn give_up(&mut self, why: Link) {
        self.closed();
        self.link = why;
    }

    /// Often: the bytes to send now, if any. All of them must go out.
    pub fn poll(&mut self, now: u32) -> Option<&[u8]> {
        if !matches!(self.link, Link::Starting | Link::Ready) {
            return None;
        }
        if self.asked.is_some() {
            if now.wrapping_sub(self.asked_at) >= ANSWER_MS {
                self.give_up(Link::NoAnswer);
            }
            return None;
        }
        let ask = if let Some(a) = self.todo.take() {
            a
        } else if self.text.is_some() {
            Ask::Send
        } else if self.fetch || now.wrapping_sub(self.fetched_at) >= POLL_MS {
            self.fetch = false;
            self.fetched_at = now;
            Ask::Next
        } else {
            return None;
        };
        let made = match ask {
            Ask::Device => self.out.set(&[&[msg::DEVICE_QUERY, msg::PROTOCOL]]),
            Ask::Start => self.out.set(&[&[msg::APP_START], &[0; 7], b"ShackBox"]),
            Ask::Time => self.out.set(&[&[msg::SET_TIME], &self.time.to_le_bytes()]),
            Ask::Channel(c) => self.out.set(&[&[msg::GET_CHANNEL, c]]),
            Ask::Contacts => self.out.set(&[&[msg::GET_CONTACTS]]),
            Ask::Next => self.out.set(&[&[msg::NEXT_MESSAGE]]),
            Ask::Send => match &self.text {
                Some((Target::Channel(c), time, t)) => self.out.set(&[
                    &[msg::SEND_CHANNEL_TEXT, 0, *c],
                    &time.to_le_bytes(),
                    t.as_str().as_bytes(),
                ]),
                Some((Target::Node(k), time, t)) => self.out.set(&[
                    &[msg::SEND_TEXT, 0, 0],
                    &time.to_le_bytes(),
                    k,
                    t.as_str().as_bytes(),
                ]),
                None => false,
            },
        };
        if !made {
            return None;
        }
        self.asked = Some(ask);
        self.asked_at = now;
        Some(self.out.bytes())
    }

    /// Bytes from the socket.
    pub fn received(&mut self, now: u32, data: &[u8]) {
        for &c in data {
            if !matches!(self.link, Link::Starting | Link::Ready) {
                return;
            }
            if self.rx.push(c) {
                let r = msg::parse(self.rx.frame());
                self.reply(now, r);
            } else if self.rx.bad {
                self.give_up(Link::NotMeshCore);
            }
        }
    }

    fn answered(&mut self, next: Option<Ask>) {
        self.asked = None;
        self.todo = next;
        self.changes += 1;
    }

    fn after_channel(&mut self, c: u8) -> Option<Ask> {
        Some(if c + 1 < self.n_channels {
            Ask::Channel(c + 1)
        } else {
            Ask::Contacts
        })
    }

    fn reply(&mut self, now: u32, r: Reply) {
        // the notices, at any time
        match r {
            Reply::Waiting => self.fetch = true,
            Reply::Heard(k) => self.move_first(&k),
            Reply::New(c) => self.keep_node(c),
            Reply::Confirmed { ack } if self.ack != 0 && ack == self.ack => {
                self.ack = 0;
                if self.send == SendState::Sent {
                    self.send = SendState::Confirmed;
                }
            }
            _ => {}
        }
        // the answers, each to its question only
        match (self.asked, r) {
            (Some(Ask::Device), Reply::Device { channels }) => {
                self.n_channels = channels.min(CHANNELS as u8);
                self.channels = [Text::EMPTY; CHANNELS];
                self.answered(Some(Ask::Start));
            }
            (Some(Ask::Start), Reply::Me { name, khz }) => {
                self.name = name;
                self.khz = khz;
                let next = if self.time != 0 {
                    Ask::Time
                } else if self.n_channels > 0 {
                    Ask::Channel(0)
                } else {
                    Ask::Contacts
                };
                self.answered(Some(next));
            }
            // refused when the board's clock is ahead: it keeps its own
            (Some(Ask::Time), Reply::Ok | Reply::Error(_)) => {
                let next = if self.n_channels > 0 {
                    Ask::Channel(0)
                } else {
                    Ask::Contacts
                };
                self.answered(Some(next));
            }
            (Some(Ask::Channel(c)), Reply::Channel { index, name }) if index == c => {
                self.channels[usize::from(c)] = name;
                let next = self.after_channel(c);
                self.answered(next);
            }
            (Some(Ask::Channel(c)), Reply::Error(_)) => {
                let next = self.after_channel(c);
                self.answered(next);
            }
            (Some(Ask::Contacts), Reply::ContactsStart) => self.asked_at = now,
            (Some(Ask::Contacts), Reply::Contact(c)) => {
                self.asked_at = now;
                self.keep_node(c);
            }
            (Some(Ask::Contacts), Reply::ContactsEnd | Reply::Error(_)) => {
                self.link = Link::Ready;
                self.fetch = true;
                self.answered(None);
            }
            (Some(Ask::Next), Reply::Message(m)) => {
                self.keep_message(m);
                self.fetch = true;
                self.answered(None);
            }
            (Some(Ask::Next), Reply::Other) => {
                self.fetch = true;
                self.answered(None);
            }
            (Some(Ask::Next), Reply::NoMore | Reply::Error(_)) => self.answered(None),
            // a channel's text is answered OK or Sent, by the board's version
            (Some(Ask::Send), Reply::Sent { .. } | Reply::Ok) => {
                self.ack = if let Reply::Sent { ack } = r { ack } else { 0 };
                self.send = SendState::Sent;
                if let Some((with, time, t)) = self.text.take() {
                    let text = Text::from_wire(t.as_str().as_bytes());
                    self.add(Message {
                        mine: true,
                        with,
                        snr4: None,
                        time,
                        text,
                    });
                }
                self.answered(None);
            }
            (Some(Ask::Send), Reply::Error(e)) => {
                self.text = None;
                self.send = SendState::Refused(e);
                self.answered(None);
            }
            _ => {}
        }
    }

    fn keep_message(&mut self, m: Received) {
        let with = match m.from {
            Ok(c) => Target::Channel(c),
            Err(k) => Target::Node(k),
        };
        self.add(Message {
            mine: false,
            with,
            snr4: m.snr4,
            time: m.time,
            text: m.text,
        });
    }

    fn add(&mut self, m: Message) {
        if self.n_messages == MESSAGES {
            self.messages.copy_within(1.., 0);
            self.n_messages -= 1;
        }
        self.messages[self.n_messages] = m;
        self.n_messages += 1;
        self.changes += 1;
    }

    /// The nodes: the one heard last first; the last one makes room.
    fn keep_node(&mut self, c: Contact) {
        let at = match self.nodes().iter().position(|n| n.key == c.key) {
            Some(i) => i,
            None => {
                self.n_nodes = (self.n_nodes + 1).min(NODES);
                self.n_nodes - 1
            }
        };
        self.nodes[at] = c;
        self.nodes[..=at].rotate_right(1);
        self.changes += 1;
    }

    fn move_first(&mut self, k: &Key) {
        if let Some(i) = self.nodes().iter().position(|n| n.key == *k) {
            self.nodes[..=i].rotate_right(1);
            self.changes += 1;
        }
    }
}
