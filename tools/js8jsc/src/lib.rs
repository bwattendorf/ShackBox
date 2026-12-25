//! Builds the JSC dictionary card file ([`js8::jsc`] gives the layout)
//! from JS8Core's `src/protocol/jsc_map.cpp.inc` (MIT; the index-ordered
//! dictionary as `JSC_TEXT` bytes and `JSC_OFFSETS`). The words are not
//! changed or reordered: the file adds the encoder's sorted index (as
//! JS8Core's `DictionaryIndex` builds it in memory: by word, then number)
//! and checks JS8Core's digest of the entries.

use js8::jsc::{HEADER, JS8CORE_COUNT, JS8CORE_DIGEST, MAGIC, MAX_WORD};

/// The dictionary read from the C++ source.
pub struct Table {
    pub text: Vec<u8>,
    pub offsets: Vec<u32>,
}

/// The numbers inside the braces after `name` (skipping `// ...` comments).
fn array(src: &str, name: &str) -> Result<Vec<u64>, String> {
    let at = src.find(name).ok_or(format!("{name} not found"))?;
    let open = src[at..].find('{').ok_or("no {")? + at + 1;
    let close = src[open..].find("};").ok_or("no };")? + open;
    let mut out = Vec::new();
    for line in src[open..close].lines() {
        let line = line.split("//").next().unwrap_or("");
        for tok in line.split(',') {
            let t = tok.trim();
            if !t.is_empty() {
                out.push(t.parse::<u64>().map_err(|e| format!("{t}: {e}"))?);
            }
        }
    }
    Ok(out)
}

/// Read `jsc_map.cpp.inc`.
pub fn parse(src: &str) -> Result<Table, String> {
    let text = array(src, "char const JSC_TEXT[")?
        .into_iter()
        .map(|v| u8::try_from(v).map_err(|_| "byte out of range".to_string()))
        .collect::<Result<Vec<u8>, String>>()?;
    let offsets = array(src, "uint32_t const JSC_OFFSETS[")?
        .into_iter()
        .map(|v| u32::try_from(v).map_err(|_| "offset out of range".to_string()))
        .collect::<Result<Vec<u32>, String>>()?;
    if offsets.len() < 2 || *offsets.last().unwrap_or(&0) as usize != text.len() {
        return Err("offsets do not end at the text's length".into());
    }
    if offsets.windows(2).any(|w| w[1] < w[0]) {
        return Err("offsets go backwards".into());
    }
    Ok(Table { text, offsets })
}

impl Table {
    pub fn count(&self) -> u32 {
        (self.offsets.len() - 1) as u32
    }

    pub fn word(&self, i: u32) -> &[u8] {
        &self.text[self.offsets[i as usize] as usize..self.offsets[i as usize + 1] as usize]
    }

    /// JS8Core's `verify_jsc_roundtrip` digest: FNV-1a over each word's
    /// 32-bit length (little-endian) and bytes, in order.
    pub fn digest(&self) -> u32 {
        let mut h: u32 = 2_166_136_261;
        let mut mix = |b: u8| {
            h ^= b as u32;
            h = h.wrapping_mul(16_777_619);
        };
        for i in 0..self.count() {
            let w = self.word(i);
            for b in (w.len() as u32).to_le_bytes() {
                mix(b);
            }
            for &b in w {
                mix(b);
            }
        }
        h
    }

    /// The card file.
    pub fn file(&self) -> Result<Vec<u8>, String> {
        let count = self.count();
        let max = (0..count).map(|i| self.word(i).len()).max().unwrap_or(0);
        if max > MAX_WORD {
            return Err(format!(
                "a word of {max} bytes; the reader takes {MAX_WORD}"
            ));
        }
        if (0..count).any(|i| self.word(i).is_empty()) {
            return Err("an empty word".into());
        }
        let mut sorted: Vec<u32> = (0..count).collect();
        sorted.sort_by(|&a, &b| self.word(a).cmp(self.word(b)).then(a.cmp(&b)));
        let mut f = Vec::with_capacity(HEADER + 8 * count as usize + self.text.len());
        f.extend_from_slice(MAGIC);
        for v in [
            count,
            self.text.len() as u32,
            max as u32,
            self.digest(),
            0,
            0,
        ] {
            f.extend_from_slice(&v.to_le_bytes());
        }
        for &o in &self.offsets {
            f.extend_from_slice(&o.to_le_bytes());
        }
        for &s in &sorted {
            f.extend_from_slice(&s.to_le_bytes());
        }
        f.extend_from_slice(&self.text);
        Ok(f)
    }

    /// Is this JS8Core's dictionary (count and digest)?
    pub fn is_js8core(&self) -> bool {
        self.count() == JS8CORE_COUNT && self.digest() == JS8CORE_DIGEST
    }
}
