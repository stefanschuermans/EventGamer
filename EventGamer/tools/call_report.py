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

"""Prints statistics from EventGamer's call logs (calls-YYYY-MM-DD.jsonl)."""

import argparse
import collections
import datetime
import json
import math
import pathlib
import statistics
import sys

DIRECTIONS = ("up", "down", "left", "right")
RESULTS = (
    ("game_over", "played to the end"),
    ("left_game", "hung up while playing"),
    ("game_timeout", "stopped pressing keys while playing"),
    ("never_started", "reached the game, hung up before starting it"),
    ("start_timeout", "reached the game, pressed no direction"),
    ("left_queue", "hung up while waiting"),
    ("queue_timeout", "stopped responding while waiting"),
    ("busy", "busy signal, all lines in use"),
    ("shutdown", "EventGamer was stopped"),
    ("error", "technical error"),
)


class Call:
    """One line of the log."""

    def __init__(self, entry):
        self.start = datetime.datetime.fromisoformat(entry["start"])
        if self.start.tzinfo is None:
            raise ValueError("start has no UTC offset")
        self.caller = str(entry["caller"])
        self.name = str(entry["name"])
        self.result = str(entry["result"])
        self.seconds = float(entry.get("call_s", 0))
        self.queue = dict(entry.get("queue", {}))
        self.game = dict(entry.get("game", {}))
        # Missing if the caller never got that far.
        self.wait = self.queue.get("wait_s")
        self.play = self.game.get("play_s")
        self.first_key = self.game.get("first_key_s")

    @property
    def had_to_wait(self):
        return self.wait is not None and self.queue.get("position", 0) > 0

    @property
    def gave_up(self):
        return self.result in ("left_queue", "queue_timeout")

    @property
    def label(self):
        return " ".join(filter(None, (self.caller or "unknown", self.name)))


def parse_time(text):
    try:
        time = datetime.datetime.fromisoformat(text)
    except ValueError:
        raise argparse.ArgumentTypeError(
            f"'{text}' is not a time like '2026-12-27' or '2026-12-27 18:00'"
        ) from None
    return time if time.tzinfo else time.astimezone()  # local time


def read_calls(paths):
    """Returns all calls by start time. Damaged lines are reported and skipped."""
    files = []
    for path in paths:
        files += sorted(path.glob("calls-*.jsonl")) if path.is_dir() else [path]
    calls = []
    for file in files:
        with open(file, encoding="utf-8", errors="replace") as lines:
            for number, line in enumerate(lines, 1):
                if not line.strip():
                    continue
                try:
                    calls.append(Call(json.loads(line)))
                except (ValueError, KeyError, TypeError, AttributeError) as error:
                    print(f"Warning: {file}:{number} skipped: {error!r}", file=sys.stderr)
    return sorted(calls, key=lambda call: call.start)


def longest_queue(calls):
    """Most callers waiting at once, without the player, and when that began."""
    changes = []
    for call in calls:
        if call.had_to_wait and call.wait > 0:
            changes.append((call.start, 1))
            changes.append((call.start + datetime.timedelta(seconds=call.wait), -1))
    longest, since, waiting = 0, None, 0
    for time, change in sorted(changes):  # at the same time, leaving comes first
        waiting += change
        if waiting > longest:
            longest, since = waiting, time
    return longest, since


def percentile(values, percent):
    """Nearest-rank percentile: always one of the values."""
    return sorted(values)[max(0, math.ceil(len(values) * percent / 100) - 1)]


def duration(seconds):
    if seconds < 60:
        return f"{seconds:.1f} s"
    minutes, seconds = divmod(round(seconds), 60)
    hours, minutes = divmod(minutes, 60)
    return f"{hours}:{minutes:02}:{seconds:02} h" if hours else f"{minutes}:{seconds:02} min"


def count(number, singular, plural=None):
    return f"{number} {singular if number == 1 else plural or singular + 's'}"


def share(part, whole):
    return f"{100 * part / whole:.0f}%" if whole else "-"


def heading(text):
    print(f"\n{text}\n{'-' * len(text)}")


def row(label, value):
    print(f"  {label:<28}{value}")


def print_overview(calls, games):
    heading("Overview")
    end = max(call.start + datetime.timedelta(seconds=call.seconds) for call in calls)
    row("Period", f"{calls[0].start:%Y-%m-%d %H:%M} to {end:%Y-%m-%d %H:%M}")
    row("Calls", len(calls))
    row("Different callers", len({call.caller for call in calls if call.caller}))
    row("Games played", len(games))
    period = (end - calls[0].start).total_seconds()
    playing = sum(call.play for call in games)
    row("Total playing time", f"{duration(playing)} ({share(playing, period)} of the period)")
    print("\n  How calls ended")
    results = collections.Counter(call.result for call in calls)
    known = dict(RESULTS)
    for result in [*known, *sorted(set(results) - set(known))]:
        if results[result]:
            number = results[result]
            print(f"  {number:>6} {share(number, len(calls)):>5}  {known.get(result, result)}")


def print_queue(calls):
    heading("Queue")
    waited = [call for call in calls if call.had_to_wait]
    if not waited:
        print("  Nobody had to wait.")
    else:
        length, since = longest_queue(calls)
        row("Had to wait", count(len(waited), "caller"))
        if length:
            row("Longest queue", f"{length} waiting, {since:%Y-%m-%d %H:%M}")
        served = [call.wait for call in waited if call.game]
        if served:
            row("Wait until playing", f"{duration(statistics.median(served))} median, "
                f"90% within {duration(percentile(served, 90))}, "
                f"{duration(max(served))} longest")
        gave_up = [call.wait for call in waited if call.gave_up]
        if gave_up:
            row("Gave up waiting", f"{count(len(gave_up), 'caller')} "
                f"({share(len(gave_up), len(waited))}), "
                f"after {duration(statistics.median(gave_up))} median")
    busy = [call for call in calls if call.result == "busy"]
    if busy:
        # A caller got through later if any call after their first busy one was accepted.
        first_busy = {}
        for call in busy:
            if call.caller:
                first_busy.setdefault(call.caller, call.start)
        later = {call.caller for call in calls if call.result != "busy"
                 and call.caller in first_busy and call.start > first_busy[call.caller]}
        row("Busy signals", f"{len(busy)} to {count(len(first_busy), 'caller')}, "
            f"{len(later)} of them got through later")


def print_game(calls, games):
    heading("Game")
    reached = [call for call in calls if call.game]
    row("Reached the game", count(len(reached), "caller"))
    row("Never started it", len(reached) - len(games))
    if not games:
        return
    longest = max(games, key=lambda call: call.play)
    row("Game length", f"{duration(statistics.median(call.play for call in games))} median, "
        f"{duration(longest.play)} longest")
    row("Longest game by", f"{longest.label}, {longest.start:%Y-%m-%d %H:%M}")
    first_keys = [call.first_key for call in games if call.first_key is not None]
    if first_keys:
        row("Time to first direction", f"{duration(statistics.median(first_keys))} median")


def print_buttons(calls, games):
    heading("Buttons")
    totals = collections.Counter()
    for call in calls:
        for key in (*DIRECTIONS, "other", "ignored"):
            totals[key] += call.game.get(key, 0)
        totals["queue"] += call.queue.get("keys", 0)
    sent = sum(totals[key] for key in DIRECTIONS)
    row("Pressed in total", sum(totals.values()))
    row("Directions in games", f"{sent} ({sent / len(games):.1f} per game)" if games else sent)
    for key in DIRECTIONS:
        row(f"  {key}", f"{totals[key]} ({share(totals[key], sent)})")
    row("Ignored, too early or late", totals["ignored"])
    row("Keys without a function", totals["other"])
    row("While waiting", totals["queue"])


def print_table(title, groups):
    """groups: label -> list of calls, in the order to print."""
    print(f"\n  {title:<12}{'calls':>6}{'games':>7}")
    most = max(len(calls) for calls in groups.values())
    for label, calls in groups.items():
        games = sum(call.play is not None for call in calls)
        bar = "#" * math.ceil(30 * len(calls) / most) if most else ""
        print(f"  {label:<12}{len(calls):>6}{games:>7}  {bar}".rstrip())


def print_times(calls):
    heading("Over time")
    hours = collections.Counter(f"{call.start:%Y-%m-%d %H}:00" for call in calls)
    busiest, number = max(hours.items(), key=lambda item: item[1])
    row("Busiest hour", f"{busiest}, {count(number, 'call')}")
    days = collections.defaultdict(list)
    by_hour = {f"{hour:02}:00": [] for hour in range(24)}
    for call in calls:
        days[f"{call.start:%Y-%m-%d}"].append(call)
        by_hour[f"{call.start:%H}:00"].append(call)
    print_table("Day", days)
    print_table("Hour of day", by_hour)


def print_people(calls, limit):
    heading("Most frequent callers")
    people = collections.defaultdict(list)
    for call in calls:
        if call.caller:
            people[call.caller].append(call)
    print(f"  {'calls':>5}{'games':>7}{'playing time':>15}  caller")
    for caller, own in sorted(people.items(), key=lambda item: (-len(item[1]), item[0]))[:limit]:
        name = next((call.name for call in reversed(own) if call.name), "")
        games = [call.play for call in own if call.play is not None]
        print(f"  {len(own):>5}{len(games):>7}{duration(sum(games)):>15}  {caller} {name}".rstrip())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=pathlib.Path, help="log directory or files")
    parser.add_argument("--since", type=parse_time, metavar="TIME",
                        help="only calls from this local time on, e.g. '2026-12-27 18:00'")
    parser.add_argument("--until", type=parse_time, metavar="TIME",
                        help="only calls before this local time")
    parser.add_argument("--top", type=int, default=10, metavar="N",
                        help="number of frequent callers to list (default: %(default)s)")
    arguments = parser.parse_args()
    try:
        calls = read_calls(arguments.logs)
    except OSError as error:
        sys.exit(f"Cannot read call log: {error}")
    calls = [call for call in calls
             if (arguments.since is None or call.start >= arguments.since)
             and (arguments.until is None or call.start < arguments.until)]
    if not calls:
        sys.exit("No calls found.")
    games = [call for call in calls if call.play is not None]
    print_overview(calls, games)
    print_queue(calls)
    print_game(calls, games)
    print_buttons(calls, games)
    print_times(calls)
    print_people(calls, arguments.top)


if __name__ == "__main__":
    main()
