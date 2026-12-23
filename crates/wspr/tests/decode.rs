//! The decoder back end against symbols made by the encoder, with the
//! channel simulated as noncoherent 4-FSK energies.
use wspr::decode::{decode, soft_from_energies};
use wspr::{pack, symbols, SYMBOLS};

struct Rng(u64);
impl Rng {
    fn u(&mut self) -> f32 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        ((x >> 11) as f64 + 0.5) as f32 / (1u64 << 53) as f32
    }
    fn gauss(&mut self) -> f32 {
        let (a, b) = (self.u(), self.u());
        (-2.0 * a.ln()).sqrt() * (2.0 * std::f32::consts::PI * b).cos()
    }
}

/// Energies at the four tones for each sent symbol: noise of unit variance
/// per quadrature component, and the sent tone with amplitude `a`.
fn channel(sent: &[u8; SYMBOLS], a: f32, rng: &mut Rng) -> [[f32; 4]; SYMBOLS] {
    let mut e = [[0.0f32; 4]; SYMBOLS];
    for (row, &s) in e.iter_mut().zip(sent) {
        for (k, v) in row.iter_mut().enumerate() {
            let amp = if k == s as usize { a } else { 0.0 };
            let (i, q) = (amp + rng.gauss(), rng.gauss());
            *v = i * i + q * q;
        }
    }
    e
}

const STEPS: u32 = 200_000;

#[test]
fn a_clean_message_decodes_to_itself() {
    for (call, grid, dbm) in [
        ("AJ4VD", "EL89", 3),
        ("W1BAW", "FN42", 37),
        ("K1ABC", "FN31", 0),
        ("G4ABC", "IO91", 60),
    ] {
        let sent = symbols(call, grid, dbm).unwrap();
        let mut rng = Rng(1);
        let e = channel(&sent, 40.0, &mut rng);
        let d = decode(&soft_from_energies(&e), STEPS).unwrap_or_else(|| panic!("{call}"));
        assert_eq!(d.message.call(), call);
        assert_eq!(d.message.grid(), grid);
        assert_eq!(d.message.dbm, dbm);
        assert_eq!(d.packed, pack(call, grid, dbm).unwrap());
    }
}

#[test]
fn decodes_through_noise_and_gets_it_right_or_says_nothing() {
    // Amplitude 3 is about 6.5 dB per tone bin, a few dB above the edge of
    // copy for this decoder. Whatever comes out must be the message sent.
    let sent = symbols("W1BAW", "FN42", 37).unwrap();
    let mut good = 0;
    for seed in 1..=40 {
        let mut rng = Rng(seed);
        let e = channel(&sent, 3.0, &mut rng);
        if let Some(d) = decode(&soft_from_energies(&e), STEPS) {
            assert_eq!(d.message.call(), "W1BAW", "wrong message with seed {seed}");
            good += 1;
        }
    }
    assert!(good >= 36, "only {good} of 40 decoded at amplitude 3");
}

#[test]
fn the_edge_of_copy_is_where_the_theory_puts_it_and_nothing_wrong_comes_out() {
    // Amplitude a gives a^2/2 per tone bin; a^2/2 = 2 is -29 dB in 2500 Hz
    // (1.4648 Hz bins), near where a good WSPR decoder stops. Count how many
    // of 30 noise seeds decode at each level (run with --nocapture to see).
    let sent = symbols("W1BAW", "FN42", 37).unwrap();
    let mut right = Vec::new();
    for a in [1.2f32, 1.6, 2.0, 2.4, 2.8] {
        let mut good = 0;
        for seed in 1..=30 {
            let mut rng = Rng(seed + 100);
            let e = channel(&sent, a, &mut rng);
            if let Some(d) = decode(&soft_from_energies(&e), STEPS) {
                assert_eq!(
                    d.message.call(),
                    "W1BAW",
                    "wrong message at amplitude {a}, seed {seed}"
                );
                good += 1;
            }
        }
        println!("amplitude {a}: {good} of 30 decoded");
        right.push(good);
    }
    assert!(
        right.windows(2).all(|w| w[0] <= w[1] + 3),
        "more signal should not decode less: {right:?}"
    );
    assert!(right[3] >= 27, "amplitude 2.4 (-28 dB): {} of 30", right[3]);
    assert!(
        right[0] <= 3,
        "amplitude 1.2 (-31 dB) should be out of reach: {}",
        right[0]
    );
}

#[test]
fn noise_alone_gives_nothing_or_a_real_looking_message_rarely() {
    let mut found = 0;
    for seed in 1..=60 {
        let mut rng = Rng(seed + 1000);
        let mut e = [[0.0f32; 4]; SYMBOLS];
        for row in e.iter_mut() {
            for v in row.iter_mut() {
                let (i, q) = (rng.gauss(), rng.gauss());
                *v = i * i + q * q;
            }
        }
        if decode(&soft_from_energies(&e), 20_000).is_some() {
            found += 1;
        }
    }
    // No CRC: some noise decodes to a valid-looking message, and callers
    // must require a repeat. It must not be most of it.
    println!("noise alone decoded {found} of 60");
    assert!(found <= 3, "{found} of 60 noise inputs decoded");
}

#[test]
fn the_step_limit_is_respected() {
    let mut rng = Rng(9);
    let mut e = [[0.0f32; 4]; SYMBOLS];
    for row in e.iter_mut() {
        for v in row.iter_mut() {
            let (i, q) = (rng.gauss(), rng.gauss());
            *v = i * i + q * q;
        }
    }
    let soft = soft_from_energies(&e);
    assert!(decode(&soft, 5).is_none());
}
