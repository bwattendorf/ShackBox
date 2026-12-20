"""CI-V commands no ShackBox tool may send to a radio (stock or ShackBox).

The same table as crates/civ/src/guard.rs RULES (the Rust test
python_tools_copy_matches checks they agree, one Rule(...) per line).
Any PC tool that writes CI-V bytes must call check_frame() on every frame
first; it raises Forbidden for a refused command and for anything that is
not exactly one well-formed frame.

Why: a stock IC-705 answers, with no password, undocumented service
commands in 1A D0..EF (a factory reset at 1A D0 and 1A E1, service and
alignment modes, calibration and service data writes; facts from sq6emm's
UNDOCUMENTED_CIV.md, MIT, see docs/PROVENANCE.md). The other rules are the
commands that key the radio or change the transmit switch, the power cap or
the band limits (Icom's published CI-V reference).
"""

from collections import namedtuple

Rule = namedtuple("Rule", "cmd sub_lo sub_hi min_data why what")

# cmd, first payload byte range (None, None: any payload), data bytes after
# it at least, reason (the Rust Refused name), what it does. First match wins.
RULES = (
    Rule(0x1A, 0xD0, 0xEF, 0, "Service", "stock's undocumented service block"),
    Rule(0x1A, 0x05, 0x05, 3, "SettingWrite", "setting writes"),
    Rule(0x1C, 0x00, 0x00, 1, "Ptt", "set TX/RX (PTT)"),
    Rule(0x1C, 0x01, 0x01, 1, "Tuner", "antenna tuner / TUNE"),
    Rule(0x17, None, None, 0, "CwSend", "send a CW message"),
    Rule(0x28, None, None, 0, "VoiceSend", "send a voice memory"),
    Rule(0x22, 0x00, 0x00, 0, "DvSend", "send DV data"),
    Rule(0x16, 0x46, 0x46, 1, "Vox", "VOX on/off"),
    Rule(0x24, 0x00, 0x00, 1, "TxPowerSetting", "TX output power setting"),
    Rule(0x24, None, None, 0, "Undocumented", "undocumented 24 xx"),
    Rule(0x1E, 0x03, 0x03, 0, "BandEdges", "user-set TX band edges"),
)


class Forbidden(ValueError):
    """A frame a ShackBox tool must not send."""


def forbidden(cmd, payload):
    """The rule (cmd, payload bytes after the command) falls under, or None."""
    payload = bytes(payload)
    for r in RULES:
        if cmd != r.cmd:
            continue
        if r.sub_lo is None:
            if len(payload) >= r.min_data:
                return r
            continue
        if payload and r.sub_lo <= payload[0] <= r.sub_hi and len(payload) - 1 >= r.min_data:
            return r
    return None


def check_frame(frame):
    """Raise Forbidden unless @frame is one well-formed CI-V frame
    (FE FE to from cmd ... FD) whose command is not on the list."""
    b = bytes(frame)
    if len(b) < 6 or b[0] != 0xFE or b[1] != 0xFE or b[-1] != 0xFD:
        raise Forbidden("not one CI-V frame")
    cmd, payload = b[4], b[5:-1]
    if any(0xFC <= x <= 0xFE for x in payload) or (cmd >= 0xFC and cmd != 0xFF):
        raise Forbidden("framing byte inside the frame")
    r = forbidden(cmd, payload)
    if r is not None:
        raise Forbidden("CI-V %02X %s refused: %s" % (cmd, payload[:1].hex().upper(), r.what))
    return b
