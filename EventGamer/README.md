# EventGamer

C++17 application with TOML configuration parsing and PJSUA2 SIP registration.
Incoming calls are answered automatically. Audio plays only when explicitly requested.
The games, Snake and Pong, run in MadMapper and are controlled by OSC over UDP.

Build from the repository root with CMake 3.20+, Ninja, Git, and a C++17 compiler:

```sh
./build_pjsua2.sh
cmake -S EventGamer -B EventGamer/build -G Ninja
cmake --build EventGamer/build
# Put your SIP password into EventGamer/example_configs/sipphonetest_password.txt before running.
./EventGamer/build/EventGamer EventGamer/example_configs/simple.toml
```

On Windows, the executable is `EventGamer/build/EventGamer.exe`.
On Linux/macOS, the top-level `build_pjsua2.sh` downloads PJPROJECT 2.17, builds
PJSUA2 and its bundled dependencies, and installs into `.deps/pjproject/install`.
Sources and build products also live under the gitignored `.deps/` directory.
It requires Git, GNU Make, pkg-config, and C/C++ compilers; on Debian install
these with `sudo apt install build-essential git pkg-config`. No sudo is used
by the script. Set `JOBS=4` to limit build parallelism. Rerunning the script
reuses the existing checkout and rebuilds/installs it. The script also sets the number
of simultaneous calls, `max_calls`, which is compiled into PJPROJECT; other PJPROJECT
builds usually allow only 4 unless `PJSUA_MAX_CALLS` is raised. Video and physical sound
device support are disabled; audio files can still be played into calls.

CMake automatically prefers this local installation and uses its pkg-config
metadata, including static link dependencies. Override the prefix with
`-DPJPROJECT_ROOT=/another/install/prefix`. Without a local installation it
searches for a system PJPROJECT installation. For other non-system prefixes,
you can also set `PKG_CONFIG_PATH` to the appropriate `lib/pkgconfig` directory.

The download/build script targets Linux/macOS. On Windows, either use a pkg-config installation
or pass `-DPJPROJECT_INCLUDE_DIR=...` and
`-DPJPROJECT_LIBRARIES="...;..."` with the SDK's complete library list (including
system and third-party dependencies), built for the same compiler and architecture.
CMake first looks for an installed toml++ package (version 3.4 or newer).
On Debian, install it with `sudo apt install libtomlplusplus-dev`.
If none is found, configuration downloads toml++ v3.4.0 from GitHub. For an offline build,
provide a local checkout using CMake's
`-DFETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS=/path/to/tomlplusplus` option.

All settings shown in `example_configs/simple.toml` are required, except the
commented-out ones: the optional sounds `queue_welcome`, `queue_music`,
`queue_goodbye`, and `game_music` (silent if omitted), `no_input_timeout_seconds` and
the `[queue]` section (defaults apply), and the `[call_log]` section (calls are not
logged if omitted). `epvpn.toml` shows a configuration with both games. There must be a
`[snake]` or a `[pong]` section, or both with different usernames; with both,
`games.start` is required.

A sound is looked up in the `audio` table of the game first, then in `[audio]`. If a
required one is in neither, EventGamer names it and stops. Besides the sounds in
`simple.toml`, Pong needs `game_starts_left`, `game_starts_right`, and
`waiting_for_opponent`, not `game_starts`, and may have `opponent_left`. With two games,
each needs `unavailable`. A game's own table must not contain sounds of the other game;
`[audio]` may contain any. Unknown keys
are rejected. `osc.address_family` accepts exactly `ipv4`, `ipv6`, or `auto`;
both ports must be integers from 1 to 65535. Audio paths are resolved relative
to the configuration file. Every audio file is opened once at startup, so a
missing or unsupported WAV file stops EventGamer before it registers with the SIP
server. Keep actual passwords out of version control.

`password_file` is required for each game and must be a relative path, resolved against
the TOML file's directory. Its text file contains one nonempty password line.
An optional final LF or CRLF is removed; spaces are preserved. Empty, unreadable,
or multiline files are rejected without including their contents in errors.
The password files of the examples are gitignored.

The executable validates configuration, starts UDP SIP on an OS-selected local
port, and registers every game's number with the configured server using digest
authentication.
`sip.server` is a hostname or IP address with an optional port, without a `sip:`
prefix. The same server is used as the account domain. This initial version
creates an IPv4 UDP transport; use an IPv4-reachable server. The OSC address
family setting does not control SIP.

Every number has its own registration. PJSUA2 refreshes a successful one automatically.
EventGamer itself sends the first registration and retries every failed one, whatever the
cause: after 5 seconds, then doubling up to once a minute, until registration succeeds.
PJSUA2's own retry is disabled because it gives up for good on failures it does not
consider transient, such as a 401 after repeated stale nonces during a server
outage. Each registration result is printed with its status code, reason, PJSIP
error, and the time until the next retry; rejected credentials keep being retried
until they are fixed in the config and the app is restarted. `cannot resolve` means
that the name in `sip.server` was not found: there is no internet connection, DNS
does not work, or the name is wrong. PJSIP's own lines, which start with a time,
call the same failure a 502, although no server sent one. The main thread polls
SIP events at intervals up to 10 ms.
No physical sound device is required.

For SIP diagnostics, run `EventGamer <config.toml> --sip-trace`. This prints
incoming/outgoing SIP messages, including addressing and authentication headers;
redact those headers before sharing a trace. Normal logging reports the bound
and advertised SIP address, incoming calls, rejected calls, and queue playback.

Each incoming call is represented by an `ActiveCall` with two WAV players: an
announcement over background music. `Client::playAudio()` plays an announcement
once and replaces the current one; `Client::playBackground()` repeats a sound until
`stopBackground()`, a new logic, or the end of the call. The background is
disconnected from the call during announcements. The conference bridge reads no
player without a listener, so the music pauses and resumes where it stopped. The
same happens to both players while the call is on hold, until the audio is active
again. Connections are tracked per player and set up again whenever the call's
audio changes, since PJSIP may replace the audio stream, e.g. on hold.
WAV files must be supported by PJSUA2 (16-bit PCM mono).

There is one `SipAccount` for each game, with its own number, queue, and sounds. PJSIP
passes an incoming call to the account whose number was called. `GameSwitch` holds the
game that is on, and `SipAccount::switch_to()` closes or opens an account: closing gives
every call in line an `UnavailableLogic`, which plays one announcement and hangs up, and
does the same with every later call. An announcement that does not finish, e.g. on hold,
ends after 60 seconds.

`SipAccount` owns every connected call, oldest first, until the phone confirms the
end; then it logs and destroys it. `CallQueue` decides who plays: it keeps the
calls in line, without owning them, as `QueueMember`s. A call leaves the line as
soon as either side ends it (`inQueue()`), so the next caller plays within one pass
of the main loop instead of waiting for the phone's confirmation. Each game provides one
seat per player: the shared `GameLogic` for Snake, the two sides of `PongMatch` for Pong.
Once there are enough calls for a game, the first ones in line get the seats; every
other one gets its own `QueueLogic`, which learns its position before it is attached.
Position 0 means that only an opponent is missing. On each pass `CallQueue::update()`
detaches the logic of calls that ended, which stops a running game after a remote hang-up,
hangs up players and next callers on hold, and sends the positions. While Pong players
hear the end of their match, nobody takes the seat of the first one to leave. After each
pass, when it is clear who plays, the queue calls `Seats::settled`. The number of
calls is limited by `max_calls` in `build_pjsua2.sh`, see the top-level README.

DTMF events print `SIP call <id>: key 9 pressed`. RTP telephone events
(RFC 2833/4733) log the start of each digit; intermediate duration updates and
release notifications are ignored. SIP INFO logs a press when its completed digit
message arrives. In-band audio tone detection is not implemented. These events describe received DTMF;
phones or PBXs may generate fixed-duration tones instead of tracking a held key.

On Linux and macOS, SIGTERM, SIGINT, SIGPIPE, or SIGQUIT requests shutdown.
On Windows, Ctrl+C, Ctrl+Break, console close/logoff/shutdown notifications, and
C runtime SIGINT/SIGTERM request shutdown. Windows can impose a deadline or omit
some console notifications; forced process termination cannot run cleanup.
Normal shutdown destroys the SIP account and endpoint, allowing unregistration,
and exits with status 0. Startup/runtime errors exit with status 1.
Configuration values and credentials are not printed on successful config loading.
TOML syntax errors include parser diagnostics and can contain source excerpts.

Open the repository root in VS Code and install the recommended clangd and
CMake Tools extensions. The workspace enables C++ format-on-save using clangd's
clang-format engine and the root `.clang-format` style. Install `clangd` on your
PATH (on Debian: `sudo apt install clangd`). Configure CMake once to generate
`EventGamer/build/compile_commands.json`, which clangd discovers automatically.

When an announcement finishes, `Logic::audioFinished(AudioKey)` is called once
on the main thread. The media-thread EOF callback only sets an atomic flag, so
logic can safely start a new sound or hang up. An announcement that is not
configured or cannot be played is reported the same way on the next pass, never from
inside `playAudio()`. Replacing an announcement interrupts it without a
notification. QueueLogic uses it to play the welcome, the position with its number,
and the key request; its check-ins follow a timer instead, so a call whose audio
stalls is still dropped. GameLogic uses it to accept directions and start the
background music after the game-start announcement, and to hang up after the
game-over announcement. PongMatch does the same once both players have heard theirs.

OSC uses standalone Asio for UDP and oscpack for message encoding/decoding.
CMake prefers installed copies; on Debian use
`sudo apt install libasio-dev liboscpack-dev`. Otherwise CMake downloads Asio
1.30.2 and a pinned oscpack revision under the ignored build directory.
Offline source overrides are `FETCHCONTENT_SOURCE_DIR_ASIO` and
`FETCHCONTENT_SOURCE_DIR_OSCPACK`.

The main loop owns `OSCTransport`, then `GameProtocol`, then the accounts with their
`GameLogic` and `PongMatch`. Each dependent object stores a reference to its dependency, which
outlives it. OSC is polled on the main thread, processing up to 64 datagrams per
iteration. Hostnames are resolved at startup; `auto` selects one family common
to the local and remote addresses, rather than opening both IPv4 and IPv6 sockets.
The bound socket is also used for outgoing messages.

`GameProtocol::sendMessage()` accepts an OSC address and typed arguments
(int32, float, string, bool, int64, double). Incoming messages are decoded into
`OSCMessage` and dispatched to an exact address handler registered with
`setHandler()`. An empty handler removes a registration. Unhandled addresses are
logged. The payload of game-over replies is ignored. For example (illustrative
addresses, not a defined game protocol):

```cpp
protocol.setHandler("/game/status", [](const OSCMessage& message) {
    // Validate argument types and interpret the status here.
});
protocol.sendMessage({"/game/key", {std::string{"9"}}});
```

Immediate bundles are supported, including nesting up to 16 levels. Scheduled
bundles and unsupported argument types are rejected. Malformed packets are
logged and do not stop subsequent reception. UDP send errors propagate to the
caller; delivery, acknowledgment, and retransmission are not provided.
GameLogic sends the Snake commands through GameProtocol and handles
`/snake_reply/game_over`. It treats a game as running from the player's first
forwarded direction until a game-over reply or the player leaving; game-over replies
outside a running game are ignored. PongMatch does the same with `/pong/...` and
`/pong_reply/game_over`. Both log failed sends and continue, so a network error cannot end
EventGamer.

MadMapper shows a game before its first direction. `GameScreen`, used by both games, sends
`/<game>/ready` when all seats are taken. From then until game over, a player who leaves
makes a `/<game>/stop` due. `settle()` sends it once the queue has offered the free seat to
the next caller, unless the ready of a new game has replaced it.

## Call log format

`call_log.directory` is resolved relative to the configuration file and created if
needed. If today's file cannot be written at startup, EventGamer stops; later write
errors only print a warning. Each finished call appends one line to
`calls-YYYY-MM-DD.jsonl`, named after the local date the call arrived on (wrapped here):

```json
{"start": "2026-12-27T21:14:03.120+01:00", "called": "snake", "caller": "4502", "name": "Alice",
 "result": "game_over", "call_s": 218.083,
 "queue": {"position": 3, "wait_s": 142.397, "keys": 2, "prompts": 1},
 "game": {"first_key_s": 2.104, "play_s": 66.533,
          "up": 14, "down": 11, "left": 19, "right": 17, "other": 1, "ignored": 4}}
```

| Field | Meaning |
|---|---|
| `start`, `call_s` | Arrival of the call in local time; length of the call in seconds |
| `called` | The game whose number was called, `snake` or `pong`; missing in logs from before Pong |
| `caller`, `name` | Number and display name sent by the PBX; the name may be empty |
| `queue.position` | Calls ahead when joining, including the player; 0 = straight to the game |
| `queue.wait_s` | Seconds until becoming the player, or until leaving the queue |
| `queue.keys`, `queue.prompts` | Keys pressed while waiting; key press requests played |
| `game.first_key_s` | Seconds from the end of the start announcement to the first direction |
| `game.play_s` | Seconds from the first direction to game over, or to leaving |
| `game.up`, `down`, `left`, `right` | Directions forwarded to the game |
| `game.other` | Keys without a function |
| `game.ignored` | Directions pressed during the start or game-over announcement |
| `game.opponents_left` | Pong only: matches that ended because the opponent left |

Each player of a Pong match has their own line, with their own keys and times. If a player
has several matches in one call, because opponents left, `play_s` and the keys are added
up; `wait_s` and `first_key_s` belong to the first match. The log does not say who won,
because Pong does not report it.

Parts the caller did not reach are left out, such as `game` for a caller who gave up in
the queue. `result` is one of:

| `result` | Meaning |
|---|---|
| `game_over` | Played to the end |
| `left_game`, `game_timeout` | Hung up while playing; no key for `no_input_timeout_seconds` (20 s) |
| `never_started`, `start_timeout` | Became the player without starting a game: hung up; no key for `no_input_timeout_seconds` |
| `opponent_left` | The opponent left, and the call ended before another match began |
| `left_queue`, `queue_timeout` | Hung up while waiting; did not answer the key press requests |
| `on_hold` | On hold when it was the caller's turn, or put on hold while playing |
| `unavailable` | The game was not on, or was switched off during the call |
| `busy` | Turned away because all lines were in use; has no name, duration, queue, or game |
| `shutdown`, `error` | EventGamer was stopped; the call failed technically |

Calls still connected during a normal shutdown are logged. After a crash they are lost.
`ActiveCall` owns a `CallRecord`; `QueueLogic` and `GameLogic` report each step to it
through `Logic::record()`, and `CallLog` writes it once the call has ended.

## App log format

`app-YYYY-MM-DD.jsonl` in the same directory has one line per event, named after the
local date of the event:

```json
{"time": "2026-12-27T21:00:00.000+01:00", "event": "start", "version": "0.1.0 (a6d8a88)", "config": "epvpn.toml", "max_calls": 20}
{"time": "2026-12-27T22:10:00.000+01:00", "event": "sip_offline", "called": "pong", "code": 503, "reason": "Service Unavailable"}
```

| `event` | Meaning and further fields |
|---|---|
| `start` | Ready for calls: `version` with the Git commit, `config` file, `max_calls` |
| `stop` | `reason` is the signal, such as `SIGINT` for Ctrl+C, or `error` with an `error` message |
| `start_failed` | Ended before it was ready, with the `error`; errors in the config file are only printed |
| `crash` | Found at the next start: the previous run did not stop normally. `last_alive` is up to a minute before the crash |
| `switch` | The `game` that is on from now on: `snake`, `pong`, or `none`. Also written after every `start` |
| `sip_online`, `sip_offline` | For the number of the `called` game: registered, so calls can arrive; or not, with the `reason` and SIP `code`, if there is one |
| `madmapper_silent`, `madmapper_responding` | No game-over reply within 5 s of `/snake/stop` or `/pong/stop`, unless the game was switched off; a reply arrived again |

A version ending in `-dirty` was built with uncommitted changes. Connection states are
logged only when they change. A lost SIP connection is noticed at the next registration
refresh, so up to five minutes late. MadMapper is only checked when a player leaves a
running game: there is no reply to a stop before the first direction.

A crash cannot log itself, so EventGamer writes the time to `running.txt` once a minute
and deletes the file on a normal stop. If it still exists at the next start, the previous
run crashed, was killed, or lost power. For the cause, see the console output or, on
macOS, the crash reports in `~/Library/Logs/DiagnosticReports`.

Run the tests with:

```sh
ctest --test-dir EventGamer/build --output-on-failure
```
