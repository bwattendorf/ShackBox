//! Direct tests of [`p25trunk::tsbk::parse`] for every decoded layout and
//! for the raw fall-through, plus the [`Channel`] and [`Iden`] helpers.
//! Every system, frequency and talkgroup here is made up. Receive only:
//! nothing here keys a radio; the crate never transmits or decrypts.
mod common;
use common::*;
use p25trunk::tsbk::{self, op, Channel, Iden, Site, Tsbk, SVC_EMERGENCY, SVC_PROTECTED};

fn parse(h: [u8; 10]) -> Tsbk {
    let mut h = h;
    h[0] |= 0x80; // last block
    tsbk::parse(&tsbk_bytes(h))
}

#[test]
fn group_voice_grant() {
    let t = parse(grant(SVC_EMERGENCY, 0x1234, 0xABCD, 0x123456));
    assert_eq!(
        t,
        Tsbk::Grant {
            svc: SVC_EMERGENCY,
            channel: Channel(0x1234),
            group: 0xABCD,
            source: 0x123456,
        }
    );
}

#[test]
fn grant_update_two_groups() {
    let t = parse(grant_update(0x1040, 100, 0x2050, 200));
    assert_eq!(
        t,
        Tsbk::GrantUpdate {
            a: (Channel(0x1040), 100),
            b: (Channel(0x2050), 200),
        }
    );
}

#[test]
fn grant_update_explicit_separates_tx_and_rx() {
    // The decoder keeps the transmit channel (what a receiver tunes to)
    // and the receive channel separately; the group is the last field.
    let t = parse(grant_update_explicit(SVC_EMERGENCY, 0x1050, 0x1080, 0x0321));
    assert_eq!(
        t,
        Tsbk::GrantUpdateExplicit {
            svc: SVC_EMERGENCY,
            tx: Channel(0x1050),
            rx: Channel(0x1080),
            group: 0x0321,
        }
    );
}

#[test]
fn iden_vu_fields() {
    let t = parse(iden_vu(7, 851_000_000, 12_500, false));
    let Tsbk::Iden(i) = t else {
        panic!("not an identifier: {t:?}");
    };
    assert_eq!(i.iden, 7);
    assert_eq!(i.base_hz, 851_000_000);
    assert_eq!(i.spacing_hz, 12_500);
    assert!(!i.tdma);
    // iden_vu sets no transmit offset.
    assert_eq!(i.tx_offset_hz, 0);
}

#[test]
fn iden_tdma_sets_the_phase2_flag() {
    let t = parse(iden_vu(3, 851_000_000, 12_500, true));
    let Tsbk::Iden(i) = t else {
        panic!("not an identifier");
    };
    assert!(i.tdma, "opcode 0x33 marks the channels Phase 2 (TDMA)");
    assert_eq!(i.iden, 3);
}

#[test]
fn iden_up_general_offset_and_spacing() {
    // iden_up builds a +45 MHz transmit offset (sign bit set, 180 x 250 kHz)
    // and 25 kHz spacing.
    let t = parse(iden_up(2, 851_000_000, 25_000));
    let Tsbk::Iden(i) = t else {
        panic!("not an identifier");
    };
    assert_eq!(i.iden, 2);
    assert_eq!(i.base_hz, 851_000_000);
    assert_eq!(i.spacing_hz, 25_000);
    assert_eq!(i.tx_offset_hz, 45_000_000);
    assert_eq!(i.bw_raw, 100);
    assert!(!i.tdma);
}

#[test]
fn network_status() {
    let t = parse(net_status(0xBEE00, 0x2C1, 0x1001));
    assert_eq!(
        t,
        Tsbk::Network {
            lra: 1,
            wacn: 0xBEE00,
            sysid: 0x2C1,
            channel: Channel(0x1001),
            ssc: 0x70,
        }
    );
}

#[test]
fn rfss_and_adjacent_status() {
    let r = parse(rfss_status(0x2C1, 4, 7, 0x1001));
    assert_eq!(
        r,
        Tsbk::Rfss(Site {
            lra: 1,
            flags: 1, // the 0x10 high nibble of byte 3
            sysid: 0x2C1,
            rfss: 4,
            site: 7,
            channel: Channel(0x1001),
            ssc: 0x70,
        })
    );
    // Adjacent uses the same layout but the neighbouring variant.
    let a = parse(adj_status(0x3A2, 5, 9, 0x2002));
    assert_eq!(
        a,
        Tsbk::Adjacent(Site {
            lra: 1,
            flags: 1,
            sysid: 0x3A2,
            rfss: 5,
            site: 9,
            channel: Channel(0x2002),
            ssc: 0x70,
        })
    );
}

#[test]
fn protected_block_is_raw_never_guessed() {
    // The protected bit (0x40) set on a grant: contents are encrypted, so
    // the decoder never reads the arguments.
    let mut h = grant(0, 0x1234, 0xABCD, 0x123456);
    h[0] |= 0x40 | 0x80; // protected + last
    assert_eq!(tsbk::parse(&tsbk_bytes(h)), Tsbk::Raw);
    assert!(tsbk::protected(&tsbk_bytes(h)));
}

#[test]
fn nonzero_manufacturer_is_raw() {
    // A manufacturer-specific block (MFID != 0) is not one of the standard
    // layouts; it is returned raw.
    let mut h = grant(0, 0x1234, 0xABCD, 0x123456);
    h[1] = 0x90; // a manufacturer ID
    h[0] |= 0x80;
    let b = tsbk_bytes(h);
    assert_eq!(tsbk::mfid(&b), 0x90);
    assert_eq!(tsbk::parse(&b), Tsbk::Raw);
}

#[test]
fn unknown_opcode_is_raw() {
    // An opcode this crate does not decode (0x15, unit registration here)
    // is returned raw, never guessed.
    let mut h = [0u8; 10];
    h[0] = 0x15;
    assert_eq!(parse(h), Tsbk::Raw);
    assert_eq!(
        tsbk::opcode(&tsbk_bytes({
            let mut x = h;
            x[0] |= 0x80;
            x
        })),
        0x15
    );
}

#[test]
fn opcode_and_flag_readers() {
    let mut h = grant(0, 0, 0, 0);
    h[0] = 0x80 | op::GRP_V_CH_GRANT; // last block, grant opcode
    let b = tsbk_bytes(h);
    assert!(tsbk::last(&b));
    assert!(!tsbk::protected(&b));
    assert_eq!(tsbk::opcode(&b), op::GRP_V_CH_GRANT);
    assert_eq!(tsbk::mfid(&b), 0);
    // Not the last block.
    let mut h2 = grant(0, 0, 0, 0);
    h2[0] = op::GRP_V_CH_GRANT; // bit 7 clear
    assert!(!tsbk::last(&tsbk_bytes(h2)));
}

#[test]
fn service_option_bits() {
    // A grant can carry both emergency and protected flags.
    let t = parse(grant(SVC_EMERGENCY | SVC_PROTECTED, 0x1234, 100, 1));
    // SVC_PROTECTED in the service options does not make the block itself
    // protected (that is the header bit); parse still reads the grant and
    // the follower treats the call as encrypted from the svc byte.
    assert_eq!(
        t,
        Tsbk::Grant {
            svc: SVC_EMERGENCY | SVC_PROTECTED,
            channel: Channel(0x1234),
            group: 100,
            source: 1,
        }
    );
}

#[test]
fn channel_splits_identifier_and_number() {
    let c = Channel(0x4ABC);
    assert_eq!(c.iden(), 4);
    assert_eq!(c.number(), 0xABC);
    // The top nibble is the identifier even at the extremes.
    assert_eq!(Channel(0xFFFF).iden(), 15);
    assert_eq!(Channel(0xFFFF).number(), 0xFFF);
    assert_eq!(Channel(0x0000).iden(), 0);
}

#[test]
fn iden_frequency_from_channel_number() {
    let i = Iden {
        iden: 1,
        base_hz: 851_000_000,
        spacing_hz: 12_500,
        tx_offset_hz: -45_000_000,
        bw_raw: 100,
        tdma: false,
    };
    assert_eq!(i.freq(0), Some(851_000_000));
    assert_eq!(i.freq(40), Some(851_500_000));
    assert_eq!(i.freq(4095), Some(851_000_000 + 4095 * 12_500));
}

#[test]
fn iden_frequency_saturates_instead_of_overflowing() {
    // A base near the top of u32 with a high channel number must not wrap:
    // the frequency does not fit in 32 bits, so None is returned.
    let i = Iden {
        iden: 1,
        base_hz: 4_000_000_000,
        spacing_hz: 1_000_000,
        tx_offset_hz: 0,
        bw_raw: 0,
        tdma: false,
    };
    assert_eq!(i.freq(0), Some(4_000_000_000));
    assert_eq!(i.freq(4095), None, "8.095 GHz does not fit in u32");
}
