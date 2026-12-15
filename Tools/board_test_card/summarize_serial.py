#!/usr/bin/env python3
"""Summarize a board serial log (capture-serial.ps1 output) per boot segment.

Usage:
    python -I Tools/board_test_card/summarize_serial.py <log> [--since HH:MM[:SS]]
        [--until HH:MM[:SS]] [--verbose] [--max-ew N]

Each log line is `HH:MM:SS.mmm [ESC[..m]<I|W|E|D|V> (<tick>) <TAG>: <text>`; ANSI colour
codes are stripped here, so logs captured before capture-serial.ps1 learned to strip
them work as well. The log is split at every `BOOT: FW` line; consecutive boots with the
same FW text are reported together. Times are time-of-day only (a log spanning several
days is not disambiguated); `--since` later than `--until` is read as wrapping midnight.
"""

import argparse
import re
import sys
from collections import Counter, OrderedDict

ANSI_RE = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")
LINE_RE = re.compile(
    r"^(\d\d):(\d\d):(\d\d)(?:\.(\d+))? ([IWEDV]) \((\d+)\) ([^:]*): ?(.*)$"
)
TICK_PAREN_RE = re.compile(r"\(\d+\)")
FW_RE = re.compile(r"^FW (.*?)(?: hooks=(\S+))?\s*$")
KV_RE = re.compile(r"(\w+)=(\S+)")
TIME_ARG_RE = re.compile(r"^(\d{1,2}):(\d\d)(?::(\d\d))?$")

PRE_BOOT = "(pre-boot)"
HEAD_LIMIT = 110


def parse_time_arg(text):
    m = TIME_ARG_RE.match(text)
    if not m:
        raise argparse.ArgumentTypeError("expected HH:MM or HH:MM:SS, got %r" % text)
    h, mi, s = int(m.group(1)), int(m.group(2)), int(m.group(3) or 0)
    if h > 23 or mi > 59 or s > 59:
        raise argparse.ArgumentTypeError("time out of range: %r" % text)
    return h * 3600 + mi * 60 + s


def strip_ansi(text):
    return ANSI_RE.sub("", text).rstrip("\r\n")


class Entry:
    __slots__ = ("stamp", "secs", "level", "tick", "tag", "text")

    def __init__(self, stamp, secs, level, tick, tag, text):
        self.stamp = stamp
        self.secs = secs
        self.level = level
        self.tick = tick
        self.tag = tag
        self.text = text


def parse_line(raw):
    """Return an Entry, or None when the line is not a log line."""
    m = LINE_RE.match(strip_ansi(raw))
    if not m:
        return None
    h, mi, s, frac, level, tick, tag, text = m.groups()
    stamp = "%s:%s:%s" % (h, mi, s) + ("." + frac if frac else "")
    return Entry(stamp, int(h) * 3600 + int(mi) * 60 + int(s), level, int(tick), tag.strip(), text)


def in_window(secs, since, until):
    if since is not None and until is not None and since > until:
        return secs >= since or secs <= until
    if since is not None and secs < since:
        return False
    if until is not None and secs > until:
        return False
    return True


class Stats:
    """Counters for one boot segment; merge() folds segments into a group."""

    def __init__(self):
        self.lines = 0
        self.first = None
        self.last = None
        self.flash_reset = Counter()
        self.sd_boot = Counter()
        self.scan_done = Counter()
        self.scan_retry = 0
        self.card_removed = 0
        self.card_inserted = 0
        self.touch_failed = 0
        self.touch_recovered = 0
        self.touch_disabled = 0
        self.hook_first = {}
        self.hook_last = {}
        self.apply_idx0 = 0
        self.apply_other = []
        self.ew = OrderedDict()

    def add(self, e):
        self.lines += 1
        if self.first is None:
            self.first = e.stamp
        self.last = e.stamp
        tag, text = e.tag, e.text
        if tag == "FLASH" and text.startswith("boot reset"):
            self.flash_reset[text[len("boot reset"):].strip()] += 1
        elif tag == "VOLUME" and text.startswith("sd boot"):
            kv = dict(KV_RE.findall(text))
            self.sd_boot["path=%s mount=%s" % (kv.get("path", "?"), kv.get("mount", "?"))] += 1
        elif tag == "Catalog" and text.startswith("Scan done"):
            kv = dict(KV_RE.findall(text))
            self.scan_done["res=%s n=%s" % (kv.get("res", "?"), kv.get("n", "?"))] += 1
        elif tag == "Catalog" and text.startswith("Scan retry"):
            self.scan_retry += 1
        elif tag == "SD" and text.startswith("Card removed"):
            self.card_removed += 1
        elif tag == "SD" and text.startswith("Card inserted"):
            self.card_inserted += 1
        elif tag == "TOUCH":
            if text.startswith("Read failed"):
                self.touch_failed += 1
            elif text.startswith("Recovered"):
                self.touch_recovered += 1
            elif text.startswith("Disabled"):
                self.touch_disabled += 1
        elif tag in ("HOOK", "FLASHHOOK"):
            line = "%s %s: %s" % (e.stamp[:8], tag, text)
            self.hook_first.setdefault(tag, line)
            self.hook_last[tag] = line
        elif tag == "gui_music" and text.startswith("Queue APPLY"):
            if re.search(r"\bidx=0\b", text):
                self.apply_idx0 += 1
            else:
                self.apply_other.append("%s %s" % (e.stamp[:8], text))
        if e.level in ("E", "W"):
            key = (e.level, tag, TICK_PAREN_RE.sub("", text).strip())
            self.ew[key] = self.ew.get(key, 0) + 1

    def merge(self, other):
        self.lines += other.lines
        if self.first is None:
            self.first = other.first
        if other.last is not None:
            self.last = other.last
        for name in ("flash_reset", "sd_boot", "scan_done"):
            getattr(self, name).update(getattr(other, name))
        for name in ("scan_retry", "card_removed", "card_inserted", "touch_failed",
                     "touch_recovered", "touch_disabled", "apply_idx0"):
            setattr(self, name, getattr(self, name) + getattr(other, name))
        for tag, line in other.hook_first.items():
            self.hook_first.setdefault(tag, line)
        self.hook_last.update(other.hook_last)
        self.apply_other.extend(other.apply_other)
        for key, n in other.ew.items():
            self.ew[key] = self.ew.get(key, 0) + n


class Segment:
    def __init__(self, fw_text):
        self.fw_text = fw_text  # None for the pre-boot segment
        self.stats = Stats()


def split_segments(entries):
    segments = [Segment(None)]
    for e in entries:
        if e.tag == "BOOT" and e.text.startswith("FW "):
            segments.append(Segment(e.text.strip()))
        segments[-1].stats.add(e)
    if segments[0].stats.lines == 0:
        segments.pop(0)
    return segments


def group_segments(segments):
    """Merge consecutive segments with the same FW text."""
    groups = []
    for seg in segments:
        if groups and groups[-1]["fw"] == seg.fw_text:
            groups[-1]["segments"].append(seg)
            groups[-1]["stats"].merge(seg.stats)
        else:
            stats = Stats()
            stats.merge(seg.stats)
            groups.append({"fw": seg.fw_text, "segments": [seg], "stats": stats})
    return groups


def clip(text, limit=HEAD_LIMIT):
    return text if len(text) <= limit else text[: limit - 3] + "..."


def counter_text(counter):
    if not counter:
        return "-"
    return ", ".join("%s x%d" % (k, n) for k, n in sorted(counter.items(), key=lambda kv: (-kv[1], kv[0])))


def fw_title(fw_text):
    if fw_text is None:
        return PRE_BOOT
    m = FW_RE.match(fw_text)
    if not m:
        return fw_text
    return m.group(1) + (" hooks=" + m.group(2) if m.group(2) else "")


def stats_lines(stats, indent, max_ew):
    out = []
    pad = " " * indent
    out.append(pad + "FLASH boot reset: " + counter_text(stats.flash_reset))
    out.append(pad + "VOLUME sd boot: " + counter_text(stats.sd_boot))
    scan = "Scan done: " + counter_text(stats.scan_done)
    if stats.scan_retry:
        scan += "; Scan retry x%d" % stats.scan_retry
    out.append(pad + scan)
    out.append(pad + "SD card: removed x%d, inserted x%d" % (stats.card_removed, stats.card_inserted))
    if stats.touch_failed or stats.touch_recovered or stats.touch_disabled:
        out.append(pad + "TOUCH: Read failed x%d, Recovered x%d, Disabled x%d"
                   % (stats.touch_failed, stats.touch_recovered, stats.touch_disabled))
    for tag in ("HOOK", "FLASHHOOK"):
        if tag in stats.hook_first:
            first, last = stats.hook_first[tag], stats.hook_last[tag]
            out.append(pad + tag + " first: " + clip(first))
            if last != first:
                out.append(pad + tag + " last:  " + clip(last))
    if stats.apply_idx0 or stats.apply_other:
        text = "Queue APPLY: idx=0 x%d" % stats.apply_idx0
        if stats.apply_other:
            text += ", other x%d" % len(stats.apply_other)
        out.append(pad + text)
        for line in stats.apply_other[:max_ew]:
            out.append(pad + "  " + clip(line))
        if len(stats.apply_other) > max_ew:
            out.append(pad + "  ... +%d more" % (len(stats.apply_other) - max_ew))
    if stats.ew:
        ranked = sorted(stats.ew.items(), key=lambda kv: (-kv[1], kv[0]))
        out.append(pad + "E/W (%d kinds, %d lines):" % (len(ranked), sum(n for _, n in ranked)))
        for (level, tag, text), n in ranked[:max_ew]:
            out.append(pad + "  %4d x %s %s: %s" % (n, level, tag, clip(text, 90)))
        if len(ranked) > max_ew:
            out.append(pad + "  ... +%d more kinds" % (len(ranked) - max_ew))
    else:
        out.append(pad + "E/W: none")
    return out


def build_report(entries, total_lines, label, max_ew=8, verbose=False):
    segments = split_segments(entries)
    groups = group_segments(segments)
    boots = sum(1 for s in segments if s.fw_text is not None)
    out = []
    span = "-"
    if entries:
        span = "%s - %s" % (entries[0].stamp[:8], entries[-1].stamp[:8])
    out.append("%s: %d lines (%d log lines in window), %s" % (label, total_lines, len(entries), span))
    out.append("Boots: %d, firmware groups: %d" % (boots, sum(1 for g in groups if g["fw"] is not None)))
    for g in groups:
        stats = g["stats"]
        n = sum(1 for s in g["segments"] if s.fw_text is not None)
        head = "%s  boots=%d" % (fw_title(g["fw"]), n) if g["fw"] is not None else "%s  lines=%d" % (PRE_BOOT, stats.lines)
        out.append("")
        out.append("== %s  %s - %s" % (head, (stats.first or "-")[:8], (stats.last or "-")[:8]))
        body = stats_lines(stats, 2, max_ew)
        if g["fw"] is None:  # nothing is expected before the first boot: show only what is there
            body = [l for l in body if not (l.endswith(": -") or l.endswith("E/W: none") or "removed x0, inserted x0" in l)]
        out.extend(body)
        if verbose:
            out.append("  per boot:")
            for i, seg in enumerate(g["segments"], 1):
                s = seg.stats
                ew = sum(s.ew.values())
                out.append("    #%d %s - %s  lines=%d  reset[%s]  sd[%s]  scan[%s]  E/W=%d"
                           % (i, (s.first or "-")[:12], (s.last or "-")[:12], s.lines,
                              counter_text(s.flash_reset), counter_text(s.sd_boot),
                              counter_text(s.scan_done), ew))
    return out


def main(argv=None):
    parser = argparse.ArgumentParser(description="Summarize a board serial log per boot segment.")
    parser.add_argument("log", help="log written by capture-serial.ps1")
    parser.add_argument("--since", type=parse_time_arg, help="keep lines at or after HH:MM[:SS]")
    parser.add_argument("--until", type=parse_time_arg, help="keep lines at or before HH:MM[:SS]")
    parser.add_argument("--verbose", action="store_true", help="also list per-boot details")
    parser.add_argument("--max-ew", type=int, default=8, metavar="N",
                        help="show at most N distinct E/W kinds per group (default 8)")
    args = parser.parse_args(argv)

    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")

    entries = []
    total = 0
    keep = True
    with open(args.log, "r", encoding="utf-8", errors="replace") as f:
        for raw in f:
            total += 1
            e = parse_line(raw)
            if e is None:
                continue  # continuation or garbage line
            keep = in_window(e.secs, args.since, args.until)
            if keep:
                entries.append(e)
    label = args.log.replace("\\", "/").rsplit("/", 1)[-1]
    print("\n".join(build_report(entries, total, label, args.max_ew, args.verbose)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
