#!/usr/bin/env python3

# EventGamer - telephone controls for Snake in MadMapper.
# Copyright (C) 2026 Stefan Schuermans
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.
#
# SPDX-License-Identifier: GPL-3.0-or-later

"""Runs call_report.py on small made-up logs and compares the numbers it prints."""

import datetime
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parent.parent / "tools" / "call_report.py"


def game(play=None, first_key=None, **keys):
    entry = {}
    if first_key is not None:
        entry["first_key_s"] = first_key
    if play is not None:
        entry["play_s"] = play
    entry.update(dict.fromkeys(("up", "down", "left", "right", "other", "ignored"), 0))
    entry.update(keys)
    return entry


def call(start, caller, name, result, seconds=None, position=0, wait=0.0, keys=0, game=None):
    entry = {"start": start, "caller": caller, "name": name, "result": result}
    if seconds is not None:
        entry["call_s"] = seconds
        entry["queue"] = {"position": position, "wait_s": wait, "keys": keys, "prompts": 0}
    if game:
        entry["game"] = game
    return entry


def event(time, kind, **details):
    return {"time": time, "event": kind, **details}


FIRST_DAY = [
    call("2026-12-27T22:00:00.000+01:00", "4502", "Alice", "game_over", 100.0,
         game=game(80.0, 2.0, up=10, left=5, ignored=1)),
    call("2026-12-27T22:00:10.000+01:00", "7731", "Bob", "left_game", 130.0, 1, 90.0, 2,
         game(30.0, 4.0, down=4, right=1, other=3)),
    call("2026-12-27T22:00:20.000+01:00", "9000", "", "left_queue", 40.0, 2, 40.0),
    call("2026-12-27T22:00:30.000+01:00", "1234", "", "busy"),
    call("2026-12-27T22:00:31.000+01:00", "5678", "", "busy"),
]
SECOND_DAY = [
    call("2026-12-28T00:30:00.000+01:00", "4502", "Alice", "never_started", 10.0, game=game()),
    call("2026-12-28T00:40:00.000+01:00", "1234", "Jürgen", "game_over", 400.0,
         game=game(360.0, 3.0, up=20)),
]


class CallReportTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.logs = pathlib.Path(temporary.name)
        self.write("calls-2026-12-27.jsonl", FIRST_DAY)
        self.write("calls-2026-12-28.jsonl", SECOND_DAY)

    def write(self, name, entries, extra=""):
        lines = "".join(json.dumps(entry, ensure_ascii=False) + "\n" for entry in entries)
        (self.logs / name).write_text(lines + extra, encoding="utf-8")

    def report(self, *arguments):
        return subprocess.run([sys.executable, "-X", "utf8", str(SCRIPT), *map(str, arguments)],
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8")

    def expect(self, output, label, value):
        """Requires a line with this label and exactly this value."""
        values = [line.strip()[len(label):].strip() for line in output.splitlines()
                  if line.strip().startswith(label)]
        self.assertIn(value, values, f"{label!r} in:\n{output}")

    def test_whole_directory(self):
        result = self.report(self.logs)
        self.assertEqual((result.returncode, result.stderr), (0, ""))
        output = result.stdout
        self.expect(output, "Period", "2026-12-27 22:00 to 2026-12-28 00:46")
        self.expect(output, "Calls", "7")
        self.expect(output, "Different callers", "5")
        self.expect(output, "Games played", "3")
        self.expect(output, "Total playing time", "7:50 min (5% of the period)")
        self.expect(output, "2   29%", "played to the end")
        self.expect(output, "Had to wait", "2 callers")
        self.expect(output, "Longest queue", "2 waiting, 2026-12-27 22:00")
        self.expect(output, "Wait until playing",
                    "1:30 min median, 90% within 1:30 min, 1:30 min longest")
        self.expect(output, "Gave up waiting", "1 caller (50%), after 40.0 s median")
        self.expect(output, "Busy signals", "2 to 2 callers, 1 of them got through later")
        self.expect(output, "Reached the game", "4 callers")
        self.expect(output, "Never started it", "1")
        self.expect(output, "Game length", "1:20 min median, 6:00 min longest")
        self.expect(output, "Longest game by", "1234 Jürgen, 2026-12-28 00:40")
        self.expect(output, "Time to first direction", "3.0 s median")
        self.expect(output, "Pressed in total", "46")
        self.expect(output, "Directions in games", "40 (13.3 per game)")
        self.expect(output, "up", "30 (75%)")
        self.expect(output, "Ignored, too early or late", "1")
        self.expect(output, "Keys without a function", "3")
        self.expect(output, "While waiting", "2")
        self.expect(output, "Busiest hour", "2026-12-27 22:00, 5 calls")

    def test_time_range_and_single_file(self):
        # Times with an offset, so the result does not depend on the local time zone.
        output = self.report(self.logs, "--since", "2026-12-27T22:00:10+01:00",
                             "--until", "2026-12-28T00:40:00+01:00").stdout
        self.expect(output, "Calls", "5")
        self.expect(output, "Games played", "1")
        output = self.report(self.logs / "calls-2026-12-28.jsonl").stdout
        self.expect(output, "Calls", "2")

    def test_app_log(self):
        self.write("app-2026-12-27.jsonl", [
            event("2026-12-27T21:00:00.000+01:00", "start", version="1", config="a.toml"),
            event("2026-12-27T21:00:01.000+01:00", "sip_online"),
            event("2026-12-27T22:10:00.000+01:00", "sip_offline", code=503, reason="Unavailable"),
            event("2026-12-27T22:13:00.000+01:00", "sip_online"),
            event("2026-12-27T23:00:00.000+01:00", "madmapper_silent"),
        ])
        self.write("app-2026-12-28.jsonl", [
            # Crashed after 23:30, which also ends the MadMapper outage.
            event("2026-12-28T00:20:00.000+01:00", "crash",
                  last_alive="2026-12-27T23:30:00.000+01:00"),
            event("2026-12-28T00:20:00.000+01:00", "start"),
            event("2026-12-28T01:50:00.000+01:00", "stop", reason="error", error="SIP error: x"),
            event("2026-12-28T01:55:00.000+01:00", "start_failed", error="Cannot bind"),
            event("2026-12-28T02:00:00.000+01:00", "start"),
            event("2026-12-28T03:00:00.000+01:00", "stop", reason="SIGINT"),
        ])
        result = self.report(self.logs)
        self.assertEqual((result.returncode, result.stderr), (0, ""))
        output = result.stdout
        self.expect(output, "Running time", "5:00:00 h in 3 runs")
        self.expect(output, "Someone was playing", "3% of that time")
        self.expect(output, "Crashes", "1")
        self.expect(output, "2026-12-27 23:30,", "off for 50:00 min")
        self.expect(output, "Ended by an error", "2")
        self.expect(output, "2026-12-28 01:50,", "SIP error: x")
        self.expect(output, "2026-12-28 01:55,", "Cannot bind")
        self.expect(output, "No phone connection", "1 time, 3:00 min in total")
        self.expect(output, "2026-12-27 22:10", "for 3:00 min, 503 Unavailable")
        self.expect(output, "MadMapper not responding", "1 time, 30:00 min in total")
        self.expect(output, "Total playing time", "7:50 min")
        self.assertNotIn("Still running", output)
        self.assertNotIn("No sign of life", output)

        # Runs and outages are cut to the time range.
        output = self.report(self.logs, "--since", "2026-12-27T22:11:00+01:00",
                             "--until", "2026-12-27T22:21:00+01:00").stdout
        self.expect(output, "Running time", "10:00 min in 1 run")
        self.expect(output, "Crashes", "none")
        self.expect(output, "No phone connection", "1 time, 2:00 min in total")
        self.expect(output, "MadMapper not responding", "never")
        self.assertIn("No calls found.", output)

    def test_two_numbers(self):
        def pong(*arguments, **details):
            return {**call(*arguments, **details), "called": "pong"}

        self.write("calls-2026-12-27.jsonl", [
            {**FIRST_DAY[0], "called": "snake"},
            # A waits for B. After B has left, A plays C to the end.
            pong("2026-12-27T23:00:00.000+01:00", "1111", "A", "game_over", 200.0, 0, 30.0, 0,
                 game(100.0, 2.0, up=6, down=4, opponents_left=1)),
            pong("2026-12-27T23:00:30.000+01:00", "2222", "B", "left_game", 50.0, 1, 0.012, 0,
                 game(40.0, 3.0, up=5, opponents_left=0)),
            pong("2026-12-27T23:01:20.000+01:00", "3333", "C", "game_over", 80.0, 1, 0.01, 0,
                 game(60.0, 1.0, down=5, opponents_left=0)),
            pong("2026-12-27T23:10:00.000+01:00", "4444", "D", "opponent_left", 60.0, 0, 5.0, 0,
                 game(opponents_left=1)),
            pong("2026-12-27T22:00:00.000+01:00", "5555", "", "unavailable", 9.0),
        ])
        # Without a queue, as for a call that was told so at once.
        self.write("calls-2026-12-28.jsonl", [
            {"start": "2026-12-28T00:00:00.000+01:00", "caller": "5555", "name": "",
             "called": "snake", "result": "unavailable", "call_s": 8.0}])
        self.write("app-2026-12-27.jsonl", [
            event("2026-12-27T22:00:00.000+01:00", "start"),
            event("2026-12-27T22:00:00.000+01:00", "switch", game="snake"),
            event("2026-12-27T22:00:01.000+01:00", "sip_online", called="snake"),
            event("2026-12-27T22:00:01.000+01:00", "sip_online", called="pong"),
            event("2026-12-27T22:50:00.000+01:00", "switch", game="pong"),
            event("2026-12-27T23:30:00.000+01:00", "sip_offline", called="pong", code=503,
                  reason="Unavailable"),
            # The other number does not end this outage.
            event("2026-12-27T23:31:00.000+01:00", "sip_offline", called="snake", reason="DNS"),
            event("2026-12-27T23:32:00.000+01:00", "sip_online", called="snake"),
            event("2026-12-27T23:40:00.000+01:00", "sip_online", called="pong"),
            event("2026-12-28T00:40:00.000+01:00", "stop", reason="SIGINT"),
        ])
        result = self.report(self.logs)
        self.assertEqual((result.returncode, result.stderr), (0, ""))
        output = result.stdout
        self.expect(output, "Snake", "2      1  ############")
        self.expect(output, "Pong", "5      3  ##############################")
        # 80 s of Snake and matches of 40 s and 60 s, which both players logged.
        self.expect(output, "Total playing time", "3:00 min")
        self.expect(output, "2   29%", "game was not on, or was switched off")
        self.expect(output, "1   14%", "opponent left, no other match after that")
        self.expect(output, "Had to wait", "2 callers")
        self.assertNotIn("Gave up waiting", output)
        self.expect(output, "Game length", "1:20 min median, 1:20 min longest")
        self.expect(output, "Game length", "1:00 min median, 1:40 min longest")
        self.expect(output, "Reached the game", "1 caller")
        self.expect(output, "Reached the game", "4 callers")
        self.expect(output, "Matches the opponent left", "2 matches")
        self.expect(output, "No phone connection Snake", "1 time, 1:00 min in total")
        self.expect(output, "No phone connection Pong", "1 time, 10:00 min in total")

    def test_crash_after_last_sign_of_life(self):
        self.write("app-2026-12-27.jsonl", [
            event("2026-12-27T21:00:00.000+01:00", "start"),
            event("2026-12-27T21:00:40.000+01:00", "sip_online"),
            event("2026-12-27T21:05:00.000+01:00", "start_failed", error="Cannot bind"),
            event("2026-12-27T21:10:40.000+01:00", "crash",
                  last_alive="2026-12-27T21:00:00.000+01:00"),
            event("2026-12-27T21:10:40.000+01:00", "start"),
            event("2026-12-27T21:20:40.000+01:00", "stop", reason="SIGINT"),
        ])
        output = self.report(self.logs).stdout
        self.expect(output, "2026-12-27 21:00,", "off for 10:00 min")
        self.expect(output, "Running time", "10:40 min in 2 runs")

    def test_run_without_end(self):
        now = datetime.datetime.now().astimezone()
        ago = lambda **time: (now - datetime.timedelta(**time)).isoformat(timespec="milliseconds")
        self.write("app-now.jsonl", [event(ago(hours=2), "start")])
        (self.logs / "running.txt").write_text(ago(seconds=30))
        self.assertIn("Still running", self.report(self.logs).stdout)
        (self.logs / "running.txt").write_text(ago(hours=1))
        output = self.report(self.logs).stdout
        self.assertIn("No sign of life since", output)
        self.expect(output, "Running time", "1:00:00 h in 1 run")
        output = self.report(self.logs, "--until", ago(minutes=90)).stdout
        self.assertNotIn("No sign of life", output)
        self.expect(output, "Running time", "30:00 min in 1 run")
        (self.logs / "running.txt").write_text("")  # damaged
        self.assertEqual(self.report(self.logs).returncode, 0)

    def test_damaged_lines_are_skipped(self):
        self.write("calls-2026-12-28.jsonl", SECOND_DAY, '[]\n{"start": "x"}\n\n{"start": "2026-')
        result = self.report(self.logs)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stderr.count("skipped"), 3)
        self.expect(result.stdout, "Calls", "7")

    def test_only_busy_calls(self):
        self.write("calls-2026-12-27.jsonl", FIRST_DAY[3:])
        self.write("calls-2026-12-28.jsonl", [])
        result = self.report(self.logs)
        self.assertEqual((result.returncode, result.stderr), (0, ""))
        self.expect(result.stdout, "Busy signals", "2 to 2 callers, 0 of them got through later")

    def test_nothing_to_report(self):
        self.assertNotEqual(self.report(self.logs, "--since", "2027-01-01").returncode, 0)
        missing = self.report(self.logs / "missing.jsonl")
        self.assertEqual((missing.returncode, missing.stdout), (1, ""))
        self.assertIn("Cannot read log", missing.stderr)


if __name__ == "__main__":
    unittest.main()
