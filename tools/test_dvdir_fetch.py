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

    def test_unsupported_sources_not_fetched(self):
        # No source is terms_ok, so --fetch --enable ysf pulls nothing.
        report = []
        got = d.fetch_enabled(["ysf"], report)
        self.assertEqual(got, [])


if __name__ == "__main__":
    unittest.main(verbosity=2)
