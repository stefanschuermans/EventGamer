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

"""Prints statistics from EventGamer's logs: calls-*.jsonl and app-*.jsonl."""

import argparse
import collections
import datetime
import json
import math
import pathlib
import statistics
import sys

GAMES = ("snake", "pong")
DIRECTIONS = ("up", "down", "left", "right")
RESULTS = (
    ("game_over", "played to the end"),
    ("left_game", "hung up while playing"),
    ("game_timeout", "stopped pressing keys while playing"),
    ("never_started", "reached the game, hung up before starting it"),
    ("start_timeout", "reached the game, pressed no direction"),
    ("opponent_left", "opponent left, no other match after that"),
    ("left_queue", "hung up while waiting"),
    ("queue_timeout", "stopped responding while waiting"),
    ("on_hold", "on hold when it was their turn, or while playing"),
    ("unavailable", "game was not on, or was switched off"),
    ("busy", "busy signal, all lines in use"),
    ("shutdown", "EventGamer was stopped"),
    ("error", "technical error"),
)


class Call:
    """One line of the log."""

    def __init__(self, entry):
        self.start = parse_log_time(entry["start"])
        self.caller = str(entry["caller"])
        self.name = str(entry["name"])
        # Older logs know only Snake.
        self.called = str(entry.get("called", "snake"))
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
        if self.wait is None:
            return False
        if self.called == "pong":
            # The first of two callers waits for the second, who plays at once.
            return self.wait >= 1
        return self.queue.get("position", 0) > 0

    @property
    def laser(self):
        """This call's part of the playing time: both players of a match log all of it."""
        return self.play / 2 if self.called == "pong" else self.play

    @property
    def gave_up(self):
        return self.result in ("left_queue", "queue_timeout")

    @property
    def label(self):
        return " ".join(filter(None, (self.caller or "unknown", self.name)))


class Event:
    """One line of the app log."""

    def __init__(self, entry):
        self.time = parse_log_time(entry["time"])
        self.kind = str(entry["event"])
        self.called = str(entry.get("called", "snake"))
        self.last_alive = None
        if entry.get("last_alive"):
            self.last_alive = parse_log_time(entry["last_alive"])
        # An error message, or why the phone connection was lost.
        self.text = str(entry.get("error") or entry.get("reason") or "")
        if entry.get("code"):
            self.text = f"{entry['code']} {self.text}".strip()
        self.failed = "error" in entry


class Span:
    """A time from start to end, such as a run or an outage."""

    def __init__(self, start, text=""):
        self.start = start
        self.end = None
        self.text = text

    @property
    def seconds(self):
        return (self.end - self.start).total_seconds()


class AppHistory:
    """What the app log says about EventGamer itself, limited to a time range."""

    def __init__(self, events, alive, since, until):
        self.known = bool(events)
        self.runs = []
        self.crashes = []  # from the last sign of life to the next start
        self.errors = []
        self.numbers = [game for game in GAMES if any(
            event.called == game for event in events if event.kind.startswith("sip_"))]
        self.outages = collections.defaultdict(list)  # by number, and "madmapper"
        self.open_run = None  # has not ended, or crashed without a start since
        run, open_outages, last = None, {}, None

        def end_run(time):
            nonlocal run
            if run:
                run.end = max(run.start, time)
                self.runs.append(run)
            for outage in open_outages.values():
                outage.end = max(outage.start, time)
            open_outages.clear()
            run = None

        def begin_outage(name, event):
            if name not in open_outages:
                open_outages[name] = Span(event.time, event.text)
                self.outages[name].append(open_outages[name])

        def end_outage(name, event):
            if name in open_outages:
                open_outages.pop(name).end = event.time

        for event in events:
            if event.kind == "start":
                if run:  # its end is missing, for example in a deleted file
                    end_run(last)
                run = Span(event.time)
            elif event.kind == "crash":
                # Entries after the last sign of life show that it ran longer.
                signs = [time for time in (event.last_alive, last) if time]
                crash = Span(max(signs, default=event.time))
                crash.end = event.time
                self.crashes.append(crash)
                end_run(crash.start)
            elif event.kind in ("stop", "start_failed"):
                if event.failed:
                    self.errors.append(Span(event.time, event.text))
                    self.errors[-1].end = event.time
                if event.kind == "stop":
                    end_run(event.time)
            elif event.kind == "sip_offline":
                begin_outage(event.called, event)
            elif event.kind == "sip_online":
                end_outage(event.called, event)
            elif event.kind == "madmapper_silent":
                begin_outage("madmapper", event)
            elif event.kind == "madmapper_responding":
                end_outage("madmapper", event)
            if event.kind != "start_failed":  # may be a second EventGamer
                last = event.time
        if run:
            self.open_run = run
            end_run(max([last, *alive]))
            if until and self.open_run.end > until:
                self.open_run = None  # what happened after the time range is not of interest

        self.runs = clipped(self.runs, since, until)
        self.crashes = clipped(self.crashes, since, until)
        self.errors = clipped(self.errors, since, until)
        for name, spans in self.outages.items():
            self.outages[name] = clipped(spans, since, until)
        if self.open_run not in self.runs:
            self.open_run = None

    def running_at(self, time):
        return any(run.start <= time <= run.end for run in self.runs)


def clipped(spans, since, until):
    """Cuts the spans to the time range and drops those outside of it."""
    inside = []
    for span in spans:
        if (since and span.end < since) or (until and span.start >= until):
            continue
        span.start = max(span.start, since) if since else span.start
        span.end = min(span.end, until) if until else span.end
        inside.append(span)
    return inside


def parse_log_time(text):
    time = datetime.datetime.fromisoformat(text)
    if time.tzinfo is None:
        raise ValueError(f"{text} has no UTC offset")
    return time


def parse_time(text):
    try:
        time = datetime.datetime.fromisoformat(text)
    except ValueError:
        raise argparse.ArgumentTypeError(
            f"'{text}' is not a time like '2026-12-27' or '2026-12-27 18:00'"
        ) from None
    return time if time.tzinfo else time.astimezone()  # local time


def read_logs(paths):
    """Returns calls and events by time, and when running EventGamers were last alive.

    Damaged lines are reported and skipped.
    """
    files, alive = [], []
    for path in paths:
        if not path.is_dir():
            files.append(path)
            continue
        files += sorted([*path.glob("calls-*.jsonl"), *path.glob("app-*.jsonl")])
        try:
            alive.append(parse_log_time((path / "running.txt").read_text(encoding="utf-8")))
        except (OSError, ValueError):
            pass  # not running, or damaged by a power failure
    calls, events = [], []
    for file in files:
        with open(file, encoding="utf-8", errors="replace") as lines:
            for number, line in enumerate(lines, 1):
                if not line.strip():
                    continue
                try:
                    entry = json.loads(line)
                    if "event" in entry:
                        events.append(Event(entry))
                    else:
                        calls.append(Call(entry))
                except (ValueError, KeyError, TypeError, AttributeError) as error:
                    print(f"Warning: {file}:{number} skipped: {error!r}", file=sys.stderr)
    # Sorting is stable: a crash and the start that reports it stay in this order.
    return (sorted(calls, key=lambda call: call.start),
            sorted(events, key=lambda event: event.time), alive)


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


def print_app(app, games):
    heading("EventGamer")
    running = sum(run.seconds for run in app.runs)
    row("Running time", f"{duration(running)} in {count(len(app.runs), 'run')}")
    playing = sum(call.laser for call in games if app.running_at(call.start))
    row("Someone was playing", f"{share(playing, running)} of that time")
    if app.open_run:
        end = app.open_run.end
        age = datetime.datetime.now(datetime.timezone.utc) - end
        if age < datetime.timedelta(minutes=3):  # updated once a minute
            row("Still running", f"since {app.open_run.start:%Y-%m-%d %H:%M}")
        else:
            row("No sign of life since", f"{end:%Y-%m-%d %H:%M}, without a normal stop")
    row("Crashes", len(app.crashes) or "none")
    for crash in app.crashes:
        print(f"    {crash.start:%Y-%m-%d %H:%M}, off for {duration(crash.seconds)}")
    if app.errors:
        row("Ended by an error", len(app.errors))
        for error in app.errors:
            print(f"    {error.start:%Y-%m-%d %H:%M}, {error.text}")
    numbers = app.numbers or ["snake"]
    phones = [("No phone connection" + (f" {game.title()}" if len(numbers) > 1 else ""),
               app.outages[game]) for game in numbers]
    for label, outages in (*phones, ("MadMapper not responding", app.outages["madmapper"])):
        total = sum(outage.seconds for outage in outages)
        row(label, f"{count(len(outages), 'time')}, {duration(total)} in total"
            if outages else "never")
        for outage in outages:
            print(f"    {outage.start:%Y-%m-%d %H:%M} for {duration(outage.seconds)}"
                  + (f", {outage.text}" if outage.text else ""))


def print_overview(calls, games, app_known):
    heading("Overview")
    end = max(call.start + datetime.timedelta(seconds=call.seconds) for call in calls)
    row("Period", f"{calls[0].start:%Y-%m-%d %H:%M} to {end:%Y-%m-%d %H:%M}")
    row("Calls", len(calls))
    row("Different callers", len({call.caller for call in calls if call.caller}))
    row("Games played", len(games))
    period = (end - calls[0].start).total_seconds()
    playing = sum(call.laser for call in games)
    # The app log knows the running time, which is a better measure than the period.
    row("Total playing time", duration(playing)
        + ("" if app_known else f" ({share(playing, period)} of the period)"))
    numbers = by_number(calls)
    if "pong" in numbers:
        print_table("Number", {game.title(): own for game, own in numbers.items()})
        print("  Both players of a Pong match count as one game each.")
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


def print_game(title, calls):
    heading(title)
    reached = [call for call in calls if call.game]
    games = [call for call in reached if call.play is not None]
    row("Reached the game", count(len(reached), "caller"))
    row("Never started it", len(reached) - len(games))
    left = sum(call.game.get("opponents_left", 0) for call in reached)
    if left:
        row("Matches the opponent left", count(left, "match", "matches"))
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


def by_number(calls):
    """The calls of each number that was called, in a fixed order."""
    groups = {game: [call for call in calls if call.called == game] for game in GAMES}
    return {game: own for game, own in groups.items() if own}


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
        played = duration(sum(games))
        print(f"  {len(own):>5}{len(games):>7}{played:>15}  {caller} {name}".rstrip())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=pathlib.Path,
                        help="log directory or single log files")
    parser.add_argument("--since", type=parse_time, metavar="TIME",
                        help="only calls from this local time on, e.g. '2026-12-27 18:00'")
    parser.add_argument("--until", type=parse_time, metavar="TIME",
                        help="only calls before this local time")
    parser.add_argument("--top", type=int, default=10, metavar="N",
                        help="number of frequent callers to list (default: %(default)s)")
    arguments = parser.parse_args()
    try:
        calls, events, alive = read_logs(arguments.logs)
    except OSError as error:
        sys.exit(f"Cannot read log: {error}")
    calls = [call for call in calls
             if (arguments.since is None or call.start >= arguments.since)
             and (arguments.until is None or call.start < arguments.until)]
    games = [call for call in calls if call.play is not None]
    app = AppHistory(events, alive, arguments.since, arguments.until)
    if app.known:
        print_app(app, games)
    if not calls:
        if not app.known:
            sys.exit("Nothing found.")
        print("\nNo calls found.")
        return
    print_overview(calls, games, app.known)
    print_queue(calls)
    numbers = by_number(calls)
    for game, own in numbers.items():
        print_game(game.title() if "pong" in numbers else "Game", own)
    print_buttons(calls, games)
    print_times(calls)
    print_people(calls, arguments.top)


if __name__ == "__main__":
    main()
