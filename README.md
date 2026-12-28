# EventGamer

EventGamer is an adapter tool that connects telephones to games in MadMapper,
allowing players to control them with their telephone keypad. It supports Snake, for
one player, and Pong, for two. Each game has its own phone number; one of them, or
none, is on at a time.

The tool is currently in early prototype stage.

```text
Telephones → Eventphone → SIP → EventGamer → OSC (UDP) → MadMapper / Snake or Pong
                                          ← game-over reply ←
                                          ← which game is on ←
```

Configure Eventphone to route calls to the SIP accounts used by EventGamer, one for
each game. EventGamer answers incoming calls, queues callers, and translates the
players' DTMF key presses into game controls: **2** = up, **8** = down, and for Snake
**4** = left, **6** = right. Use RTP telephone events or SIP INFO for DTMF; in-band
tone detection is not supported.

Start with [EventGamer/example_configs/simple.toml](EventGamer/example_configs/simple.toml)
for Snake alone, or [EventGamer/example_configs/epvpn.toml](EventGamer/example_configs/epvpn.toml)
for both games:

- `[sip]`: set `server` to your Eventphone SIP server. If registration fails, for
  example during a SIP server outage, EventGamer keeps retrying, at most once a minute,
  until it is registered again.
- `[snake]` and `[pong]`: one section for each game you want to offer.
  - `username`: the SIP account, i.e. the phone number of this game.
  - `password_file`: a file with the password on a single line, relative to the config
    file. Keep it out of version control.
  - `no_input_timeout_seconds` (optional, default 20, 0 to 600) hangs up on a player who
    presses no key for that long, counted from the end of the start announcement (in
    Pong, of both) and from every key. An announcement may take up to 60 seconds.
    `0` turns it off, e.g. for testing with stand-in players; then a silent player keeps
    the game until they hang up.
- `[games]`: `start` is the game that is on after the start: `snake`, `pong`, or `none`.
  Required with two games. See [Switching games](#switching-games).
- `[osc]`: set `remote_host` to the MadMapper machine and `remote_port` to its OSC
  input port. Set `bind_host` and `bind_port` for EventGamer's incoming OSC replies,
  and select `address_family` (`ipv4`, `ipv6`, or `auto`). The example uses ports
  9001 for MadMapper and 9000 for EventGamer.
- `[audio]`: set the WAV files (16-bit PCM mono) for both games. Every sound can also be
  set for one game only, in `[snake.audio]` or `[pong.audio]`, and is then used instead.
  Relative paths resolve from the config directory. In the order a caller hears them:
  - `queue_welcome` (optional): played once when a caller has to wait. A good place to
    explain the controls of the game.
  - `queue_position`: "you are at position", followed by the number: one of `digit_1`
    to `digit_9` and `number_10` to `number_20`. Every position announcement starts
    with it. Numbers above 20 are said digit by digit, with `digit_0` to `digit_9`; they
    occur only with a higher [limit of callers](#number-of-callers).
  - `waiting_for_opponent` (Pong): instead of the position, if only an opponent is
    missing.
  - `queue_press_key`: ends every check-in and asks the caller to press any key.
  - `queue_music` (optional): background music while waiting.
  - `queue_goodbye` (optional): played before hanging up on a caller who stopped
    answering.
  - `game_starts` (Snake), `game_starts_left` and `game_starts_right` (Pong): played when
    the caller's turn comes. Callers who play at once hear only this, so it should
    explain the controls too, and for Pong the side.
  - `game_music` (optional): repeats from the end of the start announcement until
    `game_over` or the end of the call.
  - `opponent_left` (Pong, optional): played to the player who stays.
  - `game_over`: played after MadMapper reports game over, before hanging up.
  - `unavailable`: the other game is on; tells which number to call instead. Required
    with two games, and different for each.
  - `no_game`: no game is on.

  Without an optional sound, that part is silent. `queue_position` used to be called
  `in_queue`; EventGamer refuses the old name at startup.
  Phone calls cut bass and treble, so pick music with a clear melody, mix it quieter
  than the announcements, and make its end run smoothly into its start.
- `[queue]` (optional): `check_interval_seconds` (default 20, 10 to 600) is how often
  a waiting caller is asked to press a key, `max_missed_checks` (default 3, 1 to 100)
  how many requests in a row may go unanswered, and `goodbye_fallback_seconds`
  (default 10, 1 to 60) how long to wait for the goodbye before hanging up anyway.
- `[call_log]` (optional): set `directory` to record every call, including the
  caller's number and name, and what happens to EventGamer itself. See [Logs](#logs).

Configuration files from before Pong, with `sip.username` and a `[game]` section, are
refused at startup; the message says what to move where.

## Switching games

Send the OSC message `/eventgamer/play` with one string, `snake`, `pong`, or `none`, to
EventGamer's bind address and port, for example from an `OSC Out` in MadMapper. The game
that was on ends at once. Its players and everybody waiting for it hear `unavailable`, or
`no_game` if none is on now, and are hung up. Later callers of that number hear the same.
Repeating the current game changes nothing.

EventGamer cannot ask MadMapper which game it shows. After a restart, `games.start`
applies until the next message, so send it again if the other game is on.

To switch by hand, for tests or if MadMapper does not do it:

```sh
EventGamer/tools/switch_game.py pong
```

It sends to `127.0.0.1:9001`, as in `epvpn.toml`; use `--host` and `--port` otherwise.

## Waiting

A waiting caller first hears the welcome and their position: the place among the
waiting callers, so 1 means "you are next". Then the queue music plays. Every
`check_interval_seconds`, counted from joining, the music pauses for the position and
a request to press any key, then resumes where it stopped. Any key before the next
request answers it. After `max_missed_checks` unanswered requests in a row, the
caller hears the goodbye and is hung up: about 80 s without a key at the defaults.
A key between requests announces the position; when the caller moves up, the new
position is announced too. A caller whose phone puts the call on hold cannot answer
and is dropped the same way.

## Snake

Configure the MadMapper Snake implementation to accept `/snake/up`,
`/snake/left`, `/snake/right`, `/snake/down`, `/snake/ready`, and `/snake/stop`, each
carrying an OSC float `1.0`: map them to `Up`, `Left`, `Right`, `Down`, `New Game`, and
`End Game`. Send `/snake_reply/game_over` back to EventGamer's configured bind address and
port when a game that had started ends, including after `/snake/stop`; use a reachable host
address rather than the wildcard `0.0.0.0`.

When a caller becomes the active player, EventGamer sends `/snake/ready`, which replaces the
idle screen with the board, and plays the game-start announcement. Only then does it forward
their directions; the first one starts the game. If `/snake/ready` gets lost, that direction
still starts it; it is never sent again. Set `Idle Screen/Ready Time` in the shader longer
than the announcement and `no_input_timeout_seconds` together, or the idle screen comes back
while the player still has time to start: 60 seconds for an announcement of 23.

The announcement should outlast MadMapper's death animation and score screen of the
previous game: until they are over, Snake ignores directions, and a `/snake/ready` shows
the board only afterwards. If the player leaves before game over (hang-up, dropped call,
no key for `no_input_timeout_seconds`, hold, or shutdown), also before the first
direction, EventGamer sends `/snake/stop`. If the next caller plays at once, it sends
only their `/snake/ready`, which replaces the game; its score is then not shown, but
counts for the highscore. A call that is on hold when its turn comes, or that the player
puts on hold, is hung up at once and the next caller plays. This needs a PBX that passes
the hold on to EventGamer; otherwise the usual timeouts apply. A game-over reply ends
the running game: EventGamer plays the game-over announcement and hangs up. Game-over
replies that arrive while no game is running, such as duplicates or the reply to a
previous player's stop, are ignored.

## Pong

Configure the MadMapper Pong implementation to accept `/pong/left/up`, `/pong/left/down`,
`/pong/right/up`, `/pong/right/down`, `/pong/ready`, and `/pong/stop`, each carrying an OSC
float `1.0`: map them to `Left Up`, `Left Down`, `Right Up`, `Right Down`, `New Game`, and
`End Game`. Send `/pong_reply/game_over` back when a match that had started ends, including
after `/pong/stop`. In the shader this is the `End/Game Over Dot`, which is off by default:
without it, EventGamer never learns that a match is over.

Two times in the shader have to be longer than Pong's `no_input_timeout_seconds`, `T`:

- `End/Idle Time`: longer than `T`, or the shader ends the match for both players before
  EventGamer drops the one who is idle.
- `Idle Screen/Ready Time`: longer than `opponent_left`, the start announcement, and `T`
  together, or the idle screen comes back while the players still have time to start.

With `T` = 20 and announcements of about 10 seconds, 30 and 45 seconds are good values.

A single caller [waits](#waiting) like any other, but hears `waiting_for_opponent`
instead of a position. As soon as a second one calls, EventGamer sends `/pong/ready`, which
replaces the idle screen with the playing field, and both hear which side they play. Once
both announcements have finished, the first direction of either player starts the match.
If `/pong/ready` gets lost, that direction still starts it; it is never sent again.
At game over, both hear the announcement and are hung up; then the next two play.

If a player hangs up, presses no key for `no_input_timeout_seconds`, or puts the call on
hold, the match ends, also before the first direction. The other player stays, keeps the
side, hears `opponent_left`, and plays the next caller, or waits for one. EventGamer sends
`/pong/stop`, once for the pair; if the next caller plays at once, it sends only the
`/pong/ready` of the new match, which replaces the old one.

The start announcements should take at least 7 seconds: that is how long Pong shows the end
of a match and the winner. Meanwhile it ignores directions, and a `/pong/ready` shows the
playing field only afterwards.

## Number of callers

Up to 20 callers can be connected at once: the players and everybody waiting, for both
numbers together. Further callers hear a busy signal. The limit is `max_calls` in `build_pjsua2.sh`. If you built
PJSUA2 before this limit was raised from 4, rerun the script once and then rebuild
EventGamer; it prints the limit it runs with at startup.

## Build and run

Build and run from the repository root:

```sh
./build_pjsua2.sh
cmake -S EventGamer -B EventGamer/build -G Ninja
cmake --build EventGamer/build
./EventGamer/build/EventGamer EventGamer/example_configs/simple.toml
```

## Logs

With a `[call_log]` section, EventGamer writes one line of JSON per finished call:
who called which game, how long they waited and played, which keys they pressed, and how the call
ended. There is one file per day, such as `EventGamer/logs/40c3/calls-2026-12-27.jsonl`.
A call belongs to the day it arrived on; restarting continues the same file.

A second daily file, such as `app-2026-12-27.jsonl`, explains quiet times: when
EventGamer was started, stopped, or crashed, when calls could not reach it, and when
MadMapper stopped responding. It also records which game was on.
[EventGamer/README.md](EventGamer/README.md#call-log-format) explains every field.

Use a separate directory for each configuration, as in `epvpn.toml` and `40c3.toml`. Calls
do not say which configuration they belong to, so a shared directory mixes the statistics.
Two running EventGamers must never share one.

Print statistics with Python 3.7 or newer, also while EventGamer is running:

```sh
EventGamer/tools/call_report.py EventGamer/logs/40c3
EventGamer/tools/call_report.py EventGamer/logs/40c3 --since "2026-12-27 18:00" --until "2026-12-28 04:00"
```

Name several directories to combine them.

The logs contain phone numbers. `EventGamer/logs/` is gitignored; if you choose another
directory, keep it out of version control too. Old files are never deleted.

See [EventGamer/README.md](EventGamer/README.md) for dependencies and build details,
and [MockMapper/README.md](MockMapper/README.md) for the OSC test receiver.

Copyright (C) 2026 Stefan Schuermans. Licensed under the GNU General Public
License, version 3 or later; see [LICENSE](LICENSE).
