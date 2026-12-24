#!/usr/bin/env python3
"""Tests for tools/dvdir_fetch.py (run: python3 -I tools/test_dvdir_fetch.py).

Made-up data throughout; no network.
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dvdir_fetch as d  # noqa: E402


class Parsers(unittest.TestCase):
    def test_dmr_drops_password(self):
        e = d.parse_dmr("BM 3100 master.example.org S3CR3TPW 62031")
        self.assertEqual(e.kind, d.DMR_MASTER)
        self.assertEqual(e.number, 3100)
        self.assertEqual(e.port, 62031)
        self.assertNotIn(b"S3CR3TPW", e.name + e.host + e.loc)

    def test_dmr_short(self):
        with self.assertRaises(d.LineError):
            d.parse_dmr("one two")

    def test_ysf(self):
        e = d.parse_ysf("12345;ROOM;Place;ysf.example.org;42000;000")
        self.assertEqual(e.number, 12345)
        self.assertEqual(e.port, 42000)
        self.assertEqual(e.host.rstrip(b"\x00"), b"ysf.example.org")

    def test_fcs(self):
        e = d.parse_fcs("FCS00199;Test Room;Testland")
        self.assertEqual(e.kind, d.FCS_REFLECTOR)
        self.assertFalse(e.supported)
        self.assertEqual(e.name.rstrip(b"\x00"), b"FCS00199")
        self.assertEqual(e.number, 199)
        self.assertEqual(e.loc.rstrip(b"\x00"), b"Test Room")
        # No host or port in the file (derived from the room id).
        self.assertEqual(e.host.rstrip(b"\x00"), b"")
        self.assertEqual(e.port, 0)

    def test_fcs_bad_designator(self):
        for bad in ("FCS;name", "XRF001;name", "FCS00A;name"):
            with self.assertRaises(d.LineError):
                d.parse_fcs(bad)

    def test_p25_bad_number(self):
        with self.assertRaises(d.LineError):
            d.parse_p25("ABC host.example 41000")

    def test_host_with_space_is_bad(self):
        with self.assertRaises(d.LineError):
            d.parse_m17("M17-X bad host 17000")

    def test_comment_and_blank(self):
        self.assertIsNone(d.parse_m17("# comment"))
        self.assertIsNone(d.parse_m17("   "))

    def test_dstar_support_flags(self):
        self.assertTrue(d.parse_dextra("XRF999 h.example").supported)
        self.assertFalse(d.parse_dplus("REF001 h.example").supported)
        self.assertFalse(d.parse_dcs("DCS002 h.example").supported)

    def test_repeater_header_and_row(self):
        p = d.make_repeater_parser()
        self.assertIsNone(p("CALL,GATEWAY,MODULE,FREQUENCY,LAT,LON,LOCATION"))
        e = p("W1ABC,w1abc.example.org,B,145.670,42.0,-71.5,Town")
        self.assertEqual(e.kind, d.DSTAR_REPEATER)
        self.assertEqual(e.number, 145670)
        self.assertEqual(e.lat_e7, 420000000)
        self.assertEqual(e.lon_e7, -715000000)
        self.assertEqual(e.flags, ord("B"))

    def test_repeater_bad_header(self):
        p = d.make_repeater_parser()
        with self.assertRaises(d.LineError):
            p("CALL,GATEWAY")

    def test_tg(self):
        p = d.make_tg_parser()
        self.assertIsNone(p("NETWORK,NUMBER,NAME"))
        e = p("BrandMeister,91,World Wide")
        self.assertEqual(e.number, 91)
        self.assertEqual(e.name.rstrip(b"\x00"), b"World Wide")


class CardFile(unittest.TestCase):
    def test_round_trip(self):
        here = os.path.dirname(os.path.abspath(__file__))
        entries, _ = d.collect_from_dir(os.path.join(here, "dvdir_samples"))
        data = d.build(entries, 1765000000)
        built, back = d.read(data)
        self.assertEqual(built, 1765000000)
        self.assertEqual(len(back), len(entries))
        self.assertNotIn(b"S3CR3TPW", data)

    def test_corrupt_refused(self):
        entries, _ = d.collect_from_dir(
            os.path.join(os.path.dirname(os.path.abspath(__file__)), "dvdir_samples"))
        data = bytearray(d.build(entries, 0))
        data[20] ^= 0xFF
        with self.assertRaises(ValueError):
            d.read(bytes(data))
        with self.assertRaises(ValueError):
            d.read(b"ZZZZ not a dvdir file")

    def test_selftest_passes(self):
        self.assertEqual(d.selftest(), 0)

    def test_unknown_source_not_fetched(self):
        report = []
        got = d.fetch_enabled(["nosuch"], report, opener=_no_net)
        self.assertEqual(got, [])


SAMPLES = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       "dvdir_samples", "dvref")


def _sample(name):
    with open(os.path.join(SAMPLES, name + ".json"), "r", encoding="utf-8") as fh:
        return fh.read()


def _no_net(*_a, **_k):
    raise AssertionError("tests must not touch the network")


class DVRefJson(unittest.TestCase):
    def test_ysf(self):
        es, lines, errs = d.parse_dvref("ysf", _sample("ysf"))
        self.assertEqual(len(es), 2)
        self.assertEqual(errs, 1)  # the entry with no host
        self.assertEqual(es[0].kind, d.YSF)
        self.assertEqual(es[0].number, 12345)
        self.assertEqual(es[0].port, 42000)
        self.assertEqual(es[0].host.rstrip(b"\x00"), b"ysf1.example.org")
        self.assertEqual(es[0].name.rstrip(b"\x00"), b"TEST ROOM")
        # No DNS name: the IPv4 address is the host.
        self.assertEqual(es[1].host.rstrip(b"\x00"), b"192.0.2.10")

    def test_m17_names_like_the_host_file(self):
        es, _, errs = d.parse_dvref("m17", _sample("m17"))
        self.assertEqual(errs, 0)
        self.assertEqual([e.name.rstrip(b"\x00") for e in es], [b"M17-XYZ", b"M17-RV"])
        self.assertEqual(es[0].port, 17000)
        self.assertEqual(es[1].port, 0)  # null port: the protocol's default
        self.assertTrue(all(e.kind == d.M17 for e in es))

    def test_p25_nxdn(self):
        es, _, errs = d.parse_dvref("p25", _sample("p25"))
        self.assertEqual((len(es), errs), (1, 1))
        self.assertEqual((es[0].kind, es[0].number, es[0].port), (d.P25, 10100, 41000))
        es, _, errs = d.parse_dvref("nxdn", _sample("nxdn"))
        self.assertEqual((es[0].kind, es[0].number), (d.NXDN, 65000))

    def test_dmr_one_entry_per_server_no_password(self):
        es, _, errs = d.parse_dvref("dmr", _sample("dmr"))
        self.assertEqual(len(es), 2)
        self.assertTrue(all(e.kind == d.DMR_MASTER and e.supported for e in es))
        self.assertEqual(es[0].port, 62031)
        self.assertEqual(es[1].host.rstrip(b"\x00"), b"192.0.2.20")
        self.assertEqual(es[0].loc.rstrip(b"\x00"), b"Example Net")

    def test_not_json_is_an_error(self):
        with self.assertRaises(ValueError):
            d.parse_dvref("ysf", "<html>not json</html>")
        with self.assertRaises(ValueError):
            d.parse_dvref("ysf", '{"status": "error", "message": "x"}')


class Credit(unittest.TestCase):
    def test_dvref_build_carries_the_credit_flag(self):
        es, _, _ = d.parse_dvref("ysf", _sample("ysf"))
        data = d.build(es, 1765000000, flags=d.FLAG_DVREF)
        self.assertEqual(data[5] & d.FLAG_DVREF, d.FLAG_DVREF)
        self.assertTrue(d.has_dvref_credit(data))
        d.read(data)  # still a good file

    def test_local_build_has_no_credit_flag(self):
        entries, _ = d.collect_from_dir(os.path.join(os.path.dirname(SAMPLES)))
        data = d.build(entries, 0)
        self.assertEqual(data[5], 0)
        self.assertFalse(d.has_dvref_credit(data))

    def test_credit_text(self):
        self.assertIn("DVRef", d.CREDIT)
        self.assertIn("CC BY 4.0", d.CREDIT)

    def test_main_sets_flag_from_a_saved_dvref_file(self):
        import tempfile
        with tempfile.TemporaryDirectory() as t:
            out = os.path.join(t, "DVDIR.BIN")
            rc = d.main(["--from", "dvref-ysf=" + os.path.join(SAMPLES, "ysf.json"),
                         "-o", out])
            self.assertEqual(rc, 0)
            with open(out, "rb") as fh:
                self.assertTrue(d.has_dvref_credit(fh.read()))


class FakeResp:
    def __init__(self, body):
        self.body = body.encode()

    def read(self):
        return self.body

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


class RateLimit(unittest.TestCase):
    def setUp(self):
        import tempfile
        self.tmp = tempfile.TemporaryDirectory()
        self.cache = self.tmp.name
        self.calls = []
        self.now = 1_800_000_000

    def tearDown(self):
        self.tmp.cleanup()

    def opener(self, req, timeout=0):
        self.calls.append(req)
        return FakeResp(_sample("ysf"))

    def get(self, force=False):
        return d.fetch_source("dvref-ysf", self.cache, "N0CALL", "https://example.net/c",
                              force=force, now=self.now, opener=self.opener)

    def test_second_fetch_within_six_hours_uses_the_cache(self):
        a = self.get()
        self.now += 6 * 3600 - 1
        b = self.get()
        self.assertEqual(len(self.calls), 1)
        self.assertEqual(a, b)

    def test_after_six_hours_fetches_again(self):
        self.get()
        self.now += 6 * 3600
        self.get()
        self.assertEqual(len(self.calls), 2)

    def test_force_fetches_again(self):
        self.get()
        self.now += 60
        self.get(force=True)
        self.assertEqual(len(self.calls), 2)

    def test_each_list_has_its_own_budget(self):
        self.get()
        d.fetch_source("dvref-m17", self.cache, "N0CALL", "https://example.net/c",
                       now=self.now, opener=lambda r, timeout=0: FakeResp(_sample("m17")))
        self.get()
        self.assertEqual(len(self.calls), 1)
        self.assertTrue(os.path.exists(os.path.join(self.cache, "dvref-m17.json")))

    def test_request_headers(self):
        self.get()
        req = self.calls[0]
        h = {k.lower(): v for k, v in req.header_items()}
        self.assertRegex(h["user-agent"], r"^ShackBox[-\w]*/\d")
        self.assertEqual(h["x-dvref-callsign"], "N0CALL")
        self.assertEqual(h["x-dvref-contact"], "https://example.net/c")
        self.assertTrue(req.full_url.startswith("https://dvref.com/api/v2/ysf/"))

    def test_callsign_not_kept_in_the_cache(self):
        self.get()
        for f in os.listdir(self.cache):
            with open(os.path.join(self.cache, f), "rb") as fh:
                self.assertNotIn(b"N0CALL", fh.read())
                
    def test_fetch_needs_callsign_and_contact(self):
        with self.assertRaises(ValueError):
            d.fetch_source("dvref-ysf", self.cache, "", "https://example.net/c",
                           now=self.now, opener=self.opener)
        with self.assertRaises(ValueError):
            d.fetch_source("dvref-ysf", self.cache, "N0CALL", "",
                           now=self.now, opener=self.opener)
        self.assertEqual(self.calls, [])

    def test_failed_fetch_still_counts(self):
        def bad(req, timeout=0):
            self.calls.append(req)
            raise OSError("down")
        with self.assertRaises(OSError):
            d.fetch_source("dvref-ysf", self.cache, "N0CALL", "https://example.net/c",
                           now=self.now, opener=bad)
        self.now += 60
        with self.assertRaises(d.TooSoon):
            d.fetch_source("dvref-ysf", self.cache, "N0CALL", "https://example.net/c",
                           now=self.now, opener=bad)
        self.assertEqual(len(self.calls), 1)


if __name__ == "__main__":
    unittest.main(verbosity=2)
