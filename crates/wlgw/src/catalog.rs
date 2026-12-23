//! The over-the-air way to get a gateway list: a catalog request, an
//! ordinary Winlink message to `INQUIRY` with the subject `REQUEST` and
//! one catalog item code per body line (Winlink FAQ, answers A820 and
//! A2570). The CMS mails the item back; it arrives with the next
//! connection, so it needs no internet at the radio.
//!
//! Only one gateway-list item is documented in a source we could read:
//! `PUB_PACTOR` (category WL2K_RMS: the public Pactor gateways). Items
//! for packet, ARDOP or VARA lists are not named in any public document
//! found, and the format of the reply is not published either, so this
//! crate writes the request but does not read the reply (see
//! docs/WINLINK_GATEWAYS.md).

/// The address catalog requests go to.
pub const INQUIRY: &[u8] = b"INQUIRY";
/// Their subject.
pub const SUBJECT: &[u8] = b"REQUEST";
/// The public Pactor gateway list (WL2K_RMS category).
pub const PUB_PACTOR: &[u8] = b"PUB_PACTOR";
/// A whole new catalog (the list of item codes).
pub const LIST: &[u8] = b"LIST";
/// Longest item code accepted.
pub const ITEM_MAX: usize = 32;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CatalogError {
    /// Not an item code: upper-case letters, digits and `_`, 1..32.
    BadItem,
    /// No items.
    Empty,
    /// The buffer is too small.
    Full,
}

/// Is `s` shaped like a catalog item code?
pub fn is_item(s: &[u8]) -> bool {
    !s.is_empty()
        && s.len() <= ITEM_MAX
        && s.iter()
            .all(|&c| c.is_ascii_uppercase() || c.is_ascii_digit() || c == b'_')
}

/// The request's body: one item per line, CR LF after each. Returns the
/// length written.
pub fn request_body(items: &[&[u8]], out: &mut [u8]) -> Result<usize, CatalogError> {
    if items.is_empty() {
        return Err(CatalogError::Empty);
    }
    let mut n = 0;
    for it in items {
        if !is_item(it) {
            return Err(CatalogError::BadItem);
        }
        for &b in it.iter().chain(b"\r\n") {
            let slot = out.get_mut(n).ok_or(CatalogError::Full)?;
            *slot = b;
            n += 1;
        }
    }
    Ok(n)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn body_lines() {
        let mut b = [0u8; 64];
        let n = request_body(&[PUB_PACTOR, LIST], &mut b).unwrap();
        assert_eq!(&b[..n], b"PUB_PACTOR\r\nLIST\r\n");
        assert_eq!(request_body(&[], &mut b), Err(CatalogError::Empty));
        assert_eq!(
            request_body(&[b"pub_pactor"], &mut b),
            Err(CatalogError::BadItem)
        );
        assert_eq!(
            request_body(&[b"PUB PACTOR"], &mut b),
            Err(CatalogError::BadItem)
        );
        assert_eq!(request_body(&[b""], &mut b), Err(CatalogError::BadItem));
        assert_eq!(
            request_body(&[PUB_PACTOR], &mut b[..11]),
            Err(CatalogError::Full)
        );
        assert_eq!(request_body(&[PUB_PACTOR], &mut b[..12]), Ok(12));
    }
}
