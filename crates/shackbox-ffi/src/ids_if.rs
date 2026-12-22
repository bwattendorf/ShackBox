//! C interface for the DMR/P25 contact picker over `IDS.BIN` (see
//! `include/shackbox_ids.h`).
//!
//! The file sits on the SD card; the firmware gives size and read callbacks
//! (the same shape `sbx_mapfile_*` use). Each call opens the file, searches
//! and fills the caller's page; there is no persistent handle, so the only
//! working memory is one [`Reader`] on the stack (about 0.6 KB: a 512-byte
//! file-cache sector plus the header) and the page the caller passes.
//! Integers and pointers only; one task.

use core::ffi::{c_char, c_int, c_void};
use ids::{Info, OpenError, Page, Query, Reader, Source, PAGE};

/// Where the bytes come from (same layout as `struct sbx_ids_src`).
#[repr(C)]
pub struct CSource {
    pub size: Option<extern "C" fn(ctx: *mut c_void) -> u32>,
    /// Read up to `n` bytes at `offset`; returns how many were read.
    pub read: Option<extern "C" fn(ctx: *mut c_void, offset: u32, buf: *mut u8, n: u32) -> u32>,
    pub ctx: *mut c_void,
}

struct Wrap<'a>(&'a CSource);

impl Source for Wrap<'_> {
    fn len(&self) -> u32 {
        self.0.size.map_or(0, |f| f(self.0.ctx))
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
        let Some(f) = self.0.read else {
            return 0;
        };
        let n = f(self.0.ctx, offset, buf.as_mut_ptr(), buf.len() as u32) as usize;
        n.min(buf.len())
    }
}

/// One contact (same layout as `struct sbx_ids_info`). The text fields are
/// NUL-terminated.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct CInfo {
    pub id: u32,
    pub callsign: [c_char; 16],
    pub name: [c_char; 48],
    pub city: [c_char; 40],
    pub state: [c_char; 32],
    pub country: [c_char; 32],
}

impl Default for CInfo {
    fn default() -> CInfo {
        CInfo {
            id: 0,
            callsign: [0; 16],
            name: [0; 48],
            city: [0; 40],
            state: [0; 32],
            country: [0; 32],
        }
    }
}

/// One page of results (same layout as `struct sbx_ids_page`).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct CPage {
    pub items: [CInfo; PAGE],
    pub count: u32,
    pub more: u32,
    pub skipped: u32,
}

impl Default for CPage {
    fn default() -> CPage {
        CPage {
            items: [CInfo::default(); PAGE],
            count: 0,
            more: 0,
            skipped: 0,
        }
    }
}

/// Copy up to `dst.len() - 1` bytes of `src`, NUL-terminating.
fn put_cstr(dst: &mut [c_char], src: &[u8]) {
    let n = src.len().min(dst.len().saturating_sub(1));
    for (d, &s) in dst.iter_mut().zip(&src[..n]) {
        *d = s as c_char;
    }
    if let Some(end) = dst.get_mut(n) {
        *end = 0;
    }
}

fn to_cinfo(i: &Info) -> CInfo {
    let mut c = CInfo {
        id: i.id,
        ..CInfo::default()
    };
    put_cstr(&mut c.callsign, i.callsign.as_bytes());
    put_cstr(&mut c.name, i.name.as_bytes());
    put_cstr(&mut c.city, i.city.as_bytes());
    put_cstr(&mut c.state, i.state.as_bytes());
    put_cstr(&mut c.country, i.country.as_bytes());
    c
}

fn open_code(e: OpenError) -> c_int {
    match e {
        OpenError::Short => -1,
        OpenError::Magic => -2,
        OpenError::Version => -3,
        OpenError::Header => -4,
    }
}

/// Open and validate the file (reads and checks the header the way the
/// firmware's `ids.c` does). 0 if it is a usable `IDS.BIN`, else negative:
/// -1 too short, -2 not `ODID`, -3 unknown version, -4 bad header, -7 bad
/// arguments.
///
/// # Safety
/// `src` is valid and its callbacks work.
#[no_mangle]
pub unsafe extern "C" fn sbx_ids_open(src: *const CSource) -> c_int {
    let Some(src) = (unsafe { src.as_ref() }) else {
        return -7;
    };
    match Reader::open(Wrap(src)) {
        Ok(_) => 0,
        Err(e) => open_code(e),
    }
}

/// Search the database and fill `out` with page `page` (0-based) of matches,
/// sorted by ID ascending, at most [`PAGE`](ids::PAGE) per page.
///
/// `kind`: 0 = ID decimal prefix, 1 = callsign prefix, 2 = name substring
/// (callsign and name are case-insensitive). `text`/`text_len` is the query
/// (need not be NUL-terminated); an empty, over-long or non-UTF-8 query
/// matches nothing. Returns the number of results placed on the page
/// (0..=`PAGE`), or negative: an open error as above, or -7 bad arguments.
///
/// # Safety
/// `src` and `out` are valid, `text` points at `text_len` readable bytes (or
/// is null with `text_len` 0), and the callbacks work.
#[no_mangle]
pub unsafe extern "C" fn sbx_ids_search(
    src: *const CSource,
    kind: c_int,
    text: *const c_char,
    text_len: u32,
    page: u32,
    out: *mut CPage,
) -> c_int {
    let (Some(src), Some(out)) = (unsafe { src.as_ref() }, unsafe { out.as_mut() }) else {
        return -7;
    };
    *out = CPage::default();

    let bytes: &[u8] = if text.is_null() || text_len == 0 {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(text as *const u8, text_len as usize) }
    };
    let s = core::str::from_utf8(bytes).unwrap_or("");
    let query = match kind {
        0 => Query::Id(s),
        1 => Query::Call(s),
        2 => Query::Name(s),
        _ => return -7,
    };

    let mut reader = match Reader::open(Wrap(src)) {
        Ok(r) => r,
        Err(e) => return open_code(e),
    };
    let mut p = Page::default();
    reader.search(query, page, &mut p);

    for (dst, info) in out.items.iter_mut().zip(p.results()) {
        *dst = to_cinfo(info);
    }
    out.count = p.count as u32;
    out.more = p.more as u32;
    out.skipped = p.skipped;
    p.count as c_int
}

#[cfg(test)]
mod tests {
    use super::*;

    // A whole in-RAM file behind the C callback shape.
    struct Buf {
        data: Vec<u8>,
    }
    extern "C" fn size(ctx: *mut c_void) -> u32 {
        let b = unsafe { &*(ctx as *const Buf) };
        b.data.len() as u32
    }
    extern "C" fn read(ctx: *mut c_void, off: u32, buf: *mut u8, n: u32) -> u32 {
        let b = unsafe { &*(ctx as *const Buf) };
        let off = off as usize;
        if off >= b.data.len() {
            return 0;
        }
        let m = (n as usize).min(b.data.len() - off);
        unsafe { core::ptr::copy_nonoverlapping(b.data[off..].as_ptr(), buf, m) };
        m as u32
    }

    // A tiny but valid single-record ODID file (one block, inline callsign
    // and name, no place), built by hand so the FFI has something to read
    // without the test-only encoder (which lives in the `ids` crate's tests).
    fn tiny_file() -> Vec<u8> {
        // classes all [8,14,20,24]
        let classes = [8u8, 14, 20, 24];
        // one block holding one record: id 3100000, call "W1BAW", name "OP"
        let mut bits: Vec<bool> = Vec::new();
        let put = |v: u32, w: u32, bits: &mut Vec<bool>| {
            for i in (0..w).rev() {
                bits.push((v >> i) & 1 == 1);
            }
        };
        let put_num = |field_w: &[u8; 4], v: u32, bits: &mut Vec<bool>| {
            let mut base = 0u32;
            for c in 0..4u32 {
                let next = base + (1u32 << field_w[c as usize]);
                if v < next {
                    put(c, 2, bits);
                    put(v - base, field_w[c as usize] as u32, bits);
                    return;
                }
                base = next;
            }
            panic!("too big");
        };
        // CALL=1 (inline), text "W1BAW"
        put_num(&classes, 1, &mut bits);
        put(5, 8, &mut bits);
        for b in b"W1BAW" {
            put(*b as u32, 8, &mut bits);
        }
        // NAME=0 (inline), text "OP"
        put_num(&classes, 0, &mut bits);
        put(2, 8, &mut bits);
        for b in b"OP" {
            put(*b as u32, 8, &mut bits);
        }
        // PLACE=0 (none)
        put_num(&classes, 0, &mut bits);

        let mut block_bits = vec![0u8; 4096];
        block_bits[0] = 0xD1;
        block_bits[2] = 1; // one record
        for (i, bit) in bits.iter().enumerate() {
            if *bit {
                block_bits[4 + i / 8] |= 1 << (7 - (i % 8));
            }
        }

        // metadata after the block
        let meta_base = 4096u32;
        let mut meta: Vec<u8> = Vec::new();
        let index_off = meta_base + meta.len() as u32;
        meta.extend_from_slice(&3_100_000u32.to_le_bytes()); // block index: first id
        let prefix_off = meta_base + meta.len() as u32;
        meta.extend_from_slice(&[0u8; 400]); // prefix map, all country 0
        let cn_off = meta_base + meta.len() as u32;
        meta.extend_from_slice(&1u32.to_le_bytes()); // country_names: count 1
        meta.extend_from_slice(&8u32.to_le_bytes()); // offset of entry 0
        meta.extend_from_slice(&[0, 3, b'U', b'S', b'A']); // shared 0, len 3
        let names_off = meta_base + meta.len() as u32;
        meta.extend_from_slice(&0u32.to_le_bytes()); // names: count 0
        let other_off = meta_base + meta.len() as u32;
        meta.extend_from_slice(&0u32.to_le_bytes()); // other table (unused)
        let dir_off = meta_base + meta.len() as u32;
        meta.extend_from_slice(&0u32.to_le_bytes()); // directory[0]: prefixes
        meta.extend_from_slice(&0u32.to_le_bytes()); // states
        meta.extend_from_slice(&0u32.to_le_bytes()); // places

        let mut body = block_bits;
        body.extend_from_slice(&meta);
        let size = body.len() as u32;

        let mut hdr = vec![0u8; 4096];
        hdr[0..4].copy_from_slice(b"ODID");
        hdr[4] = 1;
        hdr[8..12].copy_from_slice(&1u32.to_le_bytes()); // records
        hdr[12..16].copy_from_slice(&1u32.to_le_bytes()); // blocks
        hdr[16..20].copy_from_slice(&1u32.to_le_bytes()); // countries
        hdr[20..24].copy_from_slice(&4096u32.to_le_bytes());
        hdr[24..28].copy_from_slice(&size.to_le_bytes());
        hdr[32..36].copy_from_slice(&index_off.to_le_bytes());
        hdr[36..40].copy_from_slice(&prefix_off.to_le_bytes());
        hdr[40..44].copy_from_slice(&cn_off.to_le_bytes());
        hdr[44..48].copy_from_slice(&dir_off.to_le_bytes());
        hdr[48..52].copy_from_slice(&names_off.to_le_bytes());
        hdr[52..56].copy_from_slice(&other_off.to_le_bytes());
        for (f, _) in (0..5).enumerate() {
            for k in 0..4 {
                hdr[56 + f * 4 + k] = classes[k];
            }
        }
        let mut file = hdr;
        file.extend_from_slice(&body);
        file
    }

    fn csrc(b: &mut Buf) -> CSource {
        CSource {
            size: Some(size),
            read: Some(read),
            ctx: b as *mut Buf as *mut c_void,
        }
    }

    #[test]
    fn open_and_search_through_the_c_shape() {
        let mut b = Buf { data: tiny_file() };
        let src = csrc(&mut b);
        assert_eq!(unsafe { sbx_ids_open(&src) }, 0);

        let mut page = CPage::default();
        // ID prefix "31"
        let n =
            unsafe { sbx_ids_search(&src, 0, b"31".as_ptr() as *const c_char, 2, 0, &mut page) };
        assert_eq!(n, 1);
        assert_eq!(page.count, 1);
        assert_eq!(page.items[0].id, 3_100_000);
        let call: Vec<u8> = page.items[0]
            .callsign
            .iter()
            .take_while(|&&c| c != 0)
            .map(|&c| c as u8)
            .collect();
        assert_eq!(&call, b"W1BAW");

        // callsign prefix "w1" (case-insensitive)
        let n =
            unsafe { sbx_ids_search(&src, 1, b"w1".as_ptr() as *const c_char, 2, 0, &mut page) };
        assert_eq!(n, 1);

        // no match
        let n =
            unsafe { sbx_ids_search(&src, 1, b"ZZ".as_ptr() as *const c_char, 2, 0, &mut page) };
        assert_eq!(n, 0);
        assert_eq!(page.more, 0);

        // bad kind
        let n = unsafe { sbx_ids_search(&src, 9, b"x".as_ptr() as *const c_char, 1, 0, &mut page) };
        assert_eq!(n, -7);
    }

    #[test]
    fn open_rejects_junk() {
        let mut b = Buf {
            data: vec![0u8; 50],
        };
        let src = csrc(&mut b);
        assert_eq!(unsafe { sbx_ids_open(&src) }, -1);
    }
}
