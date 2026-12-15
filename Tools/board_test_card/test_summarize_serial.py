#!/usr/bin/env python3
"""串口日志汇总工具的测试：python Tools/board_test_card/test_summarize_serial.py

用 fixtures/serial_excerpt.log（2026-12-15 板测日志的节选，保留颜色码与 CR）核对分段、计数与去重；
夹具里没有的格式（Scan retry、非 idx=0 的 Queue APPLY、hooks= 后缀、时间窗）用内联文本补充。
"""

import contextlib
import io
import os
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import summarize_serial as ss  # noqa: E402

FIXTURE = os.path.join(HERE, "fixtures", "serial_excerpt.log")


def log_line(stamp, level, tick, tag, text, colour=True):
    """合成一行，与 capture-serial.ps1 的输出同形。"""
    if colour:
        code = {"I": "32", "W": "33", "E": "31"}[level]
        return "%s \x1b[0m\x1b[%sm%s (%d) %s: %s\r" % (stamp, code, level, tick, tag, text)
    return "%s %s (%d) %s: %s" % (stamp, level, tick, tag, text)


def summarize_text(lines, extra_args=()):
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "log.txt")
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write("\n".join(lines) + "\n")
        buf = io.StringIO()
        real = sys.stdout
        sys.stdout = buf
        try:
            ss.main([path] + list(extra_args))
        finally:
            sys.stdout = real
        return buf.getvalue()


def groups_of(lines, since=None, until=None):
    entries = []
    for raw in lines:
        e = ss.parse_line(raw)
        if e is not None and ss.in_window(e.secs, since, until):
            entries.append(e)
    return ss.group_segments(ss.split_segments(entries))


class ParseTests(unittest.TestCase):
    def test_ansi_and_cr_are_stripped(self):
        e = ss.parse_line(log_line("07:19:31.760", "W", 2191, "BOOT", "FW v1"))
        self.assertEqual((e.stamp, e.level, e.tick, e.tag, e.text), ("07:19:31.760", "W", 2191, "BOOT", "FW v1"))

    def test_plain_lines_parse_the_same(self):
        e = ss.parse_line(log_line("07:19:31.760", "I", 5, "SD", "Card removed.", colour=False))
        self.assertEqual((e.tag, e.text), ("SD", "Card removed."))

    def test_non_log_lines_are_ignored(self):
        self.assertIsNone(ss.parse_line("garbage without a time stamp"))
        self.assertIsNone(ss.parse_line(""))

    def test_time_args(self):
        self.assertEqual(ss.parse_time_arg("07:58"), 7 * 3600 + 58 * 60)
        self.assertEqual(ss.parse_time_arg("07:58:30"), 7 * 3600 + 58 * 60 + 30)
        with self.assertRaises(Exception):
            ss.parse_time_arg("25:00")


class FixtureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(FIXTURE, "r", encoding="utf-8") as f:
            cls.lines = f.read().split("\n")
        cls.groups = groups_of(cls.lines)

    def test_fixture_keeps_colour_codes(self):
        self.assertTrue(any("\x1b[" in l for l in self.lines))

    def test_groups_split_at_boot_and_merge_same_firmware(self):
        names = [g["fw"] for g in self.groups]
        self.assertEqual(names, [
            None,
            "FW v0.8.3-135-gbd3bafc Debug",
            "FW v0.8.3-165-g2d1410a Debug",
            "FW v0.8.3-166-g94b522e Debug",
        ])
        self.assertEqual([len(g["segments"]) for g in self.groups], [1, 1, 4, 2])

    def test_counts_for_middle_firmware(self):
        s = self.groups[2]["stats"]
        self.assertEqual(dict(s.flash_reset), {"wip_wait=0ms polls=0": 4})
        self.assertEqual(s.sd_boot["path=mount mount=fail"], 1)
        self.assertEqual(s.sd_boot["path=mount mount=ok"], 1)
        self.assertEqual(s.sd_boot["path=idle mount=-"], 2)
        self.assertEqual(dict(s.scan_done), {"res=ok n=24": 1})
        self.assertEqual((s.card_removed, s.card_inserted), (1, 0))
        self.assertEqual(s.apply_idx0, 1)
        self.assertEqual(s.apply_other, [])

    def test_touch_and_hook_lines(self):
        s = self.groups[3]["stats"]
        self.assertEqual((s.touch_failed, s.touch_recovered, s.touch_disabled), (12, 11, 1))
        self.assertTrue(s.hook_first["HOOK"].startswith("07:58:43 HOOK: flash_pressure ON"))
        self.assertTrue(s.hook_last["FLASHHOOK"].endswith("flash full after 374784 B, closing file"))

    def test_error_warning_dedup_counts(self):
        s = self.groups[3]["stats"]
        counts = {(lvl, tag, text[:12]): n for (lvl, tag, text), n in s.ew.items()}
        self.assertEqual(counts[("W", "TOUCH", "Read failed:")], 12)
        self.assertEqual(counts[("E", "TOUCH", "Disabled aft")], 1)
        self.assertEqual(sum(s.ew.values()), 17)

    def test_report_is_short_and_names_each_firmware(self):
        out = summarize_text(self.lines)
        self.assertLess(len(out.splitlines()), 60)
        for fw in ("v0.8.3-135-gbd3bafc Debug", "v0.8.3-165-g2d1410a Debug", "v0.8.3-166-g94b522e Debug"):
            self.assertIn(fw, out)
        self.assertIn("boots=4", out)
        self.assertNotIn("\x1b", out)


class InlineTests(unittest.TestCase):
    def test_scan_retry_and_apply_other_and_hooks_suffix(self):
        lines = [
            log_line("10:00:00.000", "I", 1, "BOOT", "FW v9 Debug hooks=flash,touch"),
            log_line("10:00:01.000", "I", 2, "Catalog", "Scan retry attempt=1"),
            log_line("10:00:02.000", "I", 3, "Catalog", "Scan done res=ok n=7 us=1"),
            log_line("10:00:03.000", "I", 4, "gui_music", "Queue APPLY lead=0->0 idx=0 len=12 gen=1 req=0"),
            log_line("10:00:04.000", "I", 5, "gui_music", "Queue APPLY lead=0->0 idx=3 len=12 gen=2 req=1"),
        ]
        g = groups_of(lines)[0]
        s = g["stats"]
        self.assertEqual(s.scan_retry, 1)
        self.assertEqual(s.apply_idx0, 1)
        self.assertEqual(len(s.apply_other), 1)
        self.assertIn("idx=3", s.apply_other[0])
        out = summarize_text(lines)
        self.assertIn("v9 Debug hooks=flash,touch", out)
        self.assertIn("Scan retry x1", out)
        self.assertIn("other x1", out)

    def test_idx_prefix_is_not_idx0(self):
        lines = [
            log_line("10:00:00.000", "I", 1, "BOOT", "FW v9"),
            log_line("10:00:01.000", "I", 2, "gui_music", "Queue APPLY lead=0->0 idx=05 len=12"),
        ]
        s = groups_of(lines)[0]["stats"]
        self.assertEqual((s.apply_idx0, len(s.apply_other)), (0, 1))

    def test_lines_before_first_boot_form_a_pre_boot_group(self):
        lines = [
            log_line("10:00:00.000", "W", 1, "X", "early"),
            log_line("10:00:01.000", "I", 2, "BOOT", "FW v1"),
        ]
        groups = groups_of(lines)
        self.assertIsNone(groups[0]["fw"])
        self.assertEqual(sum(groups[0]["stats"].ew.values()), 1)

    def test_no_pre_boot_group_when_log_starts_at_boot(self):
        groups = groups_of([log_line("10:00:00.000", "I", 2, "BOOT", "FW v1")])
        self.assertEqual([g["fw"] for g in groups], ["FW v1"])

    def test_paren_numbers_are_removed_when_deduping(self):
        lines = [
            log_line("10:00:00.000", "I", 1, "BOOT", "FW v1"),
            log_line("10:00:01.000", "W", 2, "X", "thing (12) happened"),
            log_line("10:00:02.000", "W", 3, "X", "thing (345) happened"),
        ]
        s = groups_of(lines)[0]["stats"]
        self.assertEqual(list(s.ew.values()), [2])

    def test_different_firmware_text_is_a_new_group_even_if_nonconsecutive(self):
        lines = [log_line("10:00:0%d.000" % i, "I", i, "BOOT", "FW " + fw)
                 for i, fw in enumerate(["a", "a", "b", "a"])]
        self.assertEqual([len(g["segments"]) for g in groups_of(lines)], [2, 1, 1])

    def test_time_window(self):
        lines = [
            log_line("10:00:00.000", "I", 1, "BOOT", "FW v1"),
            log_line("10:05:00.000", "I", 2, "BOOT", "FW v1"),
            log_line("10:10:00.000", "I", 3, "BOOT", "FW v1"),
        ]
        groups = groups_of(lines, since=ss.parse_time_arg("10:01"), until=ss.parse_time_arg("10:06:00"))
        self.assertEqual(sum(len(g["segments"]) for g in groups), 1)
        out = summarize_text(lines, ["--since", "10:01", "--until", "10:06"])
        self.assertIn("Boots: 1", out)

    def test_window_wrapping_midnight(self):
        self.assertTrue(ss.in_window(23 * 3600 + 30 * 60, 23 * 3600, 3600))
        self.assertTrue(ss.in_window(1800, 23 * 3600, 3600))
        self.assertFalse(ss.in_window(12 * 3600, 23 * 3600, 3600))

    def test_max_ew_truncates_with_more_marker(self):
        lines = [log_line("10:00:00.000", "I", 1, "BOOT", "FW v1")]
        lines += [log_line("10:00:01.000", "W", 2 + i, "X", "kind %c" % chr(97 + i)) for i in range(5)]
        out = summarize_text(lines, ["--max-ew", "2"])
        self.assertIn("+3 more kinds", out)

    def test_verbose_lists_each_boot(self):
        lines = [log_line("10:00:0%d.000" % i, "I", i, "BOOT", "FW v1") for i in range(3)]
        self.assertNotIn("per boot", summarize_text(lines))
        out = summarize_text(lines, ["--verbose"])
        self.assertIn("per boot", out)
        self.assertIn("#3", out)


if __name__ == "__main__":
    with contextlib.suppress(AttributeError):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    unittest.main()
