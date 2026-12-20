//! The Morse book page's output (web/morsebook.js) read by the radio's own
//! reader: web/test/morsebook_sample.txt is what the page makes from the
//! made-up EPUB in web/test/morsebook.test.js (that test checks the page
//! still makes exactly this file). Here the real `Book` reads it: the
//! chapters are the page's "# " lines and nothing else, the "_" guard on a
//! paragraph opening with "Chapter" is not sent and does not start a
//! chapter, and every sentence is plain sendable text.

use morse_trainer::book::{Book, Chapters, Sentence, MAX_SENTENCE};
use morse_trainer::chars::sendable;

fn sentences(text: &[u8], chunk: usize) -> Vec<Sentence> {
    let mut b = Book::new();
    let mut out = Vec::new();
    for piece in text.chunks(chunk) {
        let mut p = piece;
        while !p.is_empty() {
            let n = b.push(p);
            p = &p[n..];
            if let Some(s) = b.take() {
                out.push(s);
            }
        }
    }
    b.finish();
    while let Some(s) = b.take() {
        out.push(s);
        b.finish();
    }
    out
}

fn sample() -> Vec<u8> {
    let path = concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../web/test/morsebook_sample.txt"
    );
    std::fs::read(path).expect("web/test/morsebook_sample.txt")
}

#[test]
fn page_output_reads_as_intended() {
    let text = sample();
    let v = sentences(&text, 4096);
    let headings: Vec<(u16, &str)> = v
        .iter()
        .filter(|s| s.heading)
        .map(|s| (s.chapter, s.text.as_str()))
        .collect();
    assert_eq!(
        headings,
        [
            (1, "CHAPTER 1: THE HARBOUR"),
            (2, "CHAPTER 2: THE STORM"),
            (3, "CHAPTER III: HOME AGAIN"),
        ]
    );
    // As many chapters as the file has "# " lines.
    let marks = text
        .split(|&c| c == b'\n')
        .filter(|l| l.starts_with(b"# "))
        .count();
    assert_eq!(marks, headings.len());
    // The guarded paragraph is a plain sentence of chapter 2.
    let guarded = v
        .iter()
        .find(|s| s.text.as_str().starts_with("CHAPTER AND VERSE"))
        .expect("guarded paragraph");
    assert!(!guarded.heading);
    assert_eq!(guarded.chapter, 2);
    assert_eq!(text[guarded.start as usize - 1], b'_');
    // Title and author before the first chapter (the title its own
    // sentence; book.rs splits the initials into sentences of their own).
    assert_eq!(v[0].text.as_str(), "THE QUIET HARBOUR");
    let front: Vec<&str> = v
        .iter()
        .filter(|s| s.chapter == 0)
        .map(|s| s.text.as_str())
        .collect();
    assert_eq!(front.join(" "), "THE QUIET HARBOUR BY A. N. AUTHOR");
    for s in &v {
        assert!(s.text.len() <= MAX_SENTENCE);
        assert!(
            s.text.as_bytes().iter().all(|&c| c == b' ' || sendable(c)),
            "{s:?}"
        );
    }
    // Chapter list: "go to chapter n" finds each heading.
    let mut ch = Chapters::new();
    v.iter().for_each(|s| ch.note(s));
    assert_eq!(ch.len(), 3);
    for (n, _) in &headings {
        let m = ch.find(*n).expect("chapter start");
        // The heading sentence starts after its "# ".
        assert!(text[m.start as usize - 2..].starts_with(b"# "));
    }
}

#[test]
fn page_output_any_chunk_size() {
    let text = sample();
    let whole = sentences(&text, 4096);
    for chunk in [1, 2, 3, 7, 13, 64] {
        assert_eq!(sentences(&text, chunk), whole, "chunk {chunk}");
    }
}
