# EventGamer

EventGamer is an adapter tool that connects telephones to a Snake implementation
in MadMapper, allowing players to control the game with their telephone keypad.

The tool is currently in early prototype stage.

```text
Telephones → Eventphone → SIP → EventGamer → OSC (UDP) → MadMapper / Snake
                                          ← game-over reply ←
```

Configure Eventphone to route calls to the SIP account used by EventGamer.
EventGamer answers incoming calls, queues callers, and translates the active
player's DTMF key presses into Snake controls: **2** = up, **4** = left,
**6** = right, **8** = down. Use RTP telephone events or SIP INFO for DTMF;
in-band tone detection is not supported.

Start with [EventGamer/example_configs/simple.toml](EventGamer/example_configs/simple.toml):

- `[sip]`: set `server` and `username` to your Eventphone SIP account details.
  Put the password on a single line in the file named by `password_file`, relative
  to the config file. Keep this password file out of version control.
  If registration fails, for example during a SIP server outage, EventGamer keeps
  retrying, at most once a minute, until it is registered again.
- `[osc]`: set `remote_host` to the MadMapper machine and `remote_port` to its OSC
  input port. Set `bind_host` and `bind_port` for EventGamer's incoming OSC replies,
  and select `address_family` (`ipv4`, `ipv6`, or `auto`). The example uses ports
  9001 for MadMapper and 9000 for EventGamer.
- `[audio]`: set the WAV files (16-bit PCM mono). Relative paths resolve from the
  config directory. In the order a caller hears them:
  - `queue_welcome` (optional): played once when a caller joins.
  - `queue_position`: "you are at position", followed by `digit_0` to `digit_9` for
    each digit of the position. Every position announcement starts with it.
  - `queue_press_key`: ends every check-in and asks the caller to press any key.
  - `queue_music` (optional): background music while waiting.
  - `queue_goodbye` (optional): played before hanging up on a caller who stopped
    answering.
  - `game_starts`: played when the caller's turn comes.
  - `game_music` (optional): repeats from the end of `game_starts` until `game_over`
    or the end of the call.
  - `game_over`: played after MadMapper reports game over, before hanging up.

  Without an optional sound, that part is silent. `queue_position` used to be called
  `in_queue`; EventGamer refuses the old name at startup.
  Phone calls cut bass and treble, so pick music with a clear melody, mix it quieter
  than the announcements, and make its end run smoothly into its start.
- `[queue]` (optional): `check_interval_seconds` (default 20, 10 to 600) is how often
  a waiting caller is asked to press a key, `max_missed_checks` (default 3, 1 to 100)
  how many requests in a row may go unanswered, and `goodbye_fallback_seconds`
  (default 10, 1 to 60) how long to wait for the goodbye before hanging up anyway.
- `[game]` (optional): `no_input_timeout_seconds` (default 20, 0 to 600) hangs up on
  a player who presses no key for that long, counted from becoming the player and
  from every key. `0` turns it off, e.g. for testing with stand-in players; then a
  silent player keeps the game until they hang up.
- `[call_log]` (optional): set `directory` to record every call, including the
  caller's number and name, and what happens to EventGamer itself. See [Logs](#logs).

Configure the MadMapper Snake implementation to accept `/snake/up`,
`/snake/left`, `/snake/right`, `/snake/down`, and `/snake/stop`, each carrying an
OSC float `1.0`. A direction in the idle start state starts a new game. Send
`/snake_reply/game_over` back to EventGamer's configured bind address and port when
the game ends, including after `/snake/stop`; use a reachable host address rather
than the wildcard `0.0.0.0`.

A waiting caller first hears the welcome and their position: the number of calls
ahead, so 1 means "you are next". Then the queue music plays. Every
`check_interval_seconds`, counted from joining, the music pauses for the position and
a request to press any key, then resumes where it stopped. Any key before the next
request answers it. After `max_missed_checks` unanswered requests in a row, the
caller hears the goodbye and is hung up: about 80 s without a key at the defaults.
A key between requests announces the position; when the caller moves up, the new
position is announced too. A caller whose phone puts the call on hold cannot answer
and is dropped the same way.

When a caller becomes the active player, EventGamer plays the game-start
announcement and only then forwards their directions; the first one starts the game.
The announcement should outlast MadMapper's death animation and score screen of the
previous game. If the player leaves a running game (hang-up, dropped call, no key for
`no_input_timeout_seconds`, hold, or shutdown), EventGamer sends `/snake/stop`. A call that is on
hold when its turn comes, or that the player puts on hold, is hung up at once and
the next caller plays. This needs a PBX that passes the hold on to EventGamer;
otherwise the usual timeouts apply. A game-over reply ends
the running game: EventGamer plays the game-over announcement and hangs up. Game-over
replies that arrive while no game is running, such as duplicates or the reply to a
previous player's stop, are ignored.

Up to 20 callers can be connected at once: one player and 19 in the queue. Further
callers hear a busy signal. The limit is `max_calls` in `build_pjsua2.sh`. If you built
PJSUA2 before this limit was raised from 4, rerun the script once and then rebuild
EventGamer; it prints the limit it runs with at startup.

Build and run from the repository root:

```sh
./build_pjsua2.sh
cmake -S EventGamer -B EventGamer/build -G Ninja
cmake --build EventGamer/build
./EventGamer/build/EventGamer EventGamer/example_configs/simple.toml
```

## Logs

With a `[call_log]` section, EventGamer writes one line of JSON per finished call:
who called, how long they waited and played, which keys they pressed, and how the call
ended. There is one file per day, such as `EventGamer/logs/calls-2026-12-27.jsonl`.
A call belongs to the day it arrived on; restarting continues the same file.

A second daily file, such as `app-2026-12-27.jsonl`, explains quiet times: when
EventGamer was started, stopped, or crashed, when calls could not reach it, and when
MadMapper stopped responding. Use a separate directory for each running EventGamer.
[EventGamer/README.md](EventGamer/README.md#call-log-format) explains every field.

Print statistics with Python 3.7 or newer, also while EventGamer is running:

```sh
EventGamer/tools/call_report.py EventGamer/logs
EventGamer/tools/call_report.py EventGamer/logs --since "2026-12-27 18:00" --until "2026-12-28 04:00"
```

The logs contain phone numbers. `EventGamer/logs/` is gitignored; if you choose another
directory, keep it out of version control too. Old files are never deleted.

See [EventGamer/README.md](EventGamer/README.md) for dependencies and build details,
and [MockMapper/README.md](MockMapper/README.md) for the OSC test receiver.

Copyright (C) 2026 Stefan Schuermans. Licensed under the GNU General Public
License, version 3 or later; see [LICENSE](LICENSE).
