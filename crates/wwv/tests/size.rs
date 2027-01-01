// Reports the receiver's in-RAM size (the FFI holds one as a static). Not a
// behavioural test; it just prints, and asserts the state stays small.
#[test]
fn receiver_size() {
    let sz = core::mem::size_of::<wwv::Receiver>();
    let dec = core::mem::size_of::<wwv::Decode>();
    let tc = core::mem::size_of::<wwv::TimeCode>();
    println!("size_of Receiver = {sz} B, Decode = {dec} B, TimeCode = {tc} B");
    // Eight minutes of evidence (1440 bytes), one second of sound and the
    // folded second: until 2026-12-31 it kept one minute and read nothing
    // real (issue #257).
    assert!(sz < 2560, "receiver should be a small static, got {sz} B");
}
