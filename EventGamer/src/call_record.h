/*
 * EventGamer - telephone controls for Snake in MadMapper.
 * Copyright (C) 2026 Stefan Schuermans
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "game_id.h"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

namespace eventgamer {

struct Caller {
    std::string number; // user part of the SIP address, usually the extension
    std::string name;   // display name set by the phone or PBX, often empty
};

// Splits a SIP address such as "Alice" <sip:4502@example.org> or a bare
// sip:4502@example.org. Never fails: without a user part, number is the host.
Caller parse_caller(std::string_view address);

// Collects what happens during one call for the call log. The logic reports each
// step as it happens; the steps reached determine the result of the call. Nothing
// changes after the end, so a logic detaching from an ended call cannot change it.
// Used on the main thread only.
class CallRecord {
  public:
    using Clock = std::chrono::steady_clock;
    using WallClock = std::chrono::system_clock;

    enum class Result {
        game_over,     // played to the end
        left_game,     // hung up while playing
        game_timeout,  // stopped pressing keys while playing
        never_started, // reached the game, hung up before the first direction
        start_timeout, // reached the game, pressed no direction in time
        opponent_left, // the opponent left, and no other match began before the end
        left_queue,    // hung up while waiting
        queue_timeout, // did not answer the key press requests while waiting
        on_hold,       // on hold when it was the player's turn, or while playing
        unavailable,   // the game was not on, or was switched off during the call
        busy,          // turned away because all lines were in use
        shutdown,      // EventGamer was stopped
        error,         // the call failed technically
    };
    enum class Direction { up, down, left, right };

    struct Queue {
        unsigned int position = 0; // calls ahead when joining, including the player
        unsigned int keys = 0;
        unsigned int prompts = 0;
    };
    struct Game {
        unsigned int up = 0;
        unsigned int down = 0;
        unsigned int left = 0;
        unsigned int right = 0;
        unsigned int other = 0;          // keys without a function
        unsigned int ignored = 0;        // directions while no game could receive them
        unsigned int opponents_left = 0; // matches that ended because the opponent left
    };

    explicit CallRecord(Caller caller = {}, WallClock::time_point start = WallClock::now(),
                        Clock::time_point now = Clock::now());

    // The game whose number was called.
    void setCalled(GameId game) { called_ = game; }

    // The caller was accepted and has this many calls ahead.
    void queued(unsigned int position);
    void queueKeyPressed();
    void queuePromptPlayed();

    // Later matches of the same call add to the first one.
    void becamePlayer(Clock::time_point now = Clock::now());
    // The start announcement has finished: the first direction starts the game.
    void gameReady(Clock::time_point now = Clock::now());
    void gameStarted(Clock::time_point now = Clock::now());
    void gameOver(Clock::time_point now = Clock::now());
    // The match ended early, and the caller stays for another one.
    void opponentLeft(Clock::time_point now = Clock::now());
    void directionSent(Direction direction);
    void directionIgnored();
    void otherKeyPressed();

    // Why the call is about to end, if not because the caller hung up.
    void timedOut();
    void turnedAway();
    void shutDown();
    void failed();
    void onHold();
    // Also ends the playing time: the call goes on until the caller has been told.
    void gameUnavailable(Clock::time_point now = Clock::now());

    // The first report counts: hanging up is followed by a disconnect event.
    void ended(Clock::time_point now = Clock::now());

    Result result() const;
    const Caller &caller() const { return caller_; }
    const std::optional<GameId> &called() const { return called_; }
    WallClock::time_point start() const { return start_; }
    // Each part is empty if the caller did not get that far.
    const std::optional<Queue> &queue() const { return queue_; }
    const std::optional<Game> &game() const { return game_; }
    // These are complete once the call has ended.
    std::optional<Clock::duration> callDuration() const;
    std::optional<Clock::duration> waitDuration() const;
    // Of the first match.
    std::optional<Clock::duration> firstKeyDelay() const { return first_key_delay_; }
    // Of all matches together.
    std::optional<Clock::duration> playDuration() const;

  private:
    enum class Cause { caller, timeout, busy, shutdown, error, hold, unavailable };
    using Moment = std::optional<Clock::time_point>;

    void setCause(Cause cause);
    // Keeps the time of the current match and gets ready for another one.
    void stopPlaying(Clock::time_point now);
    static std::optional<Clock::duration> between(const Moment &from, const Moment &to);

    Caller caller_;
    std::optional<GameId> called_;
    WallClock::time_point start_;
    Moment arrived_;
    Moment became_player_;
    Moment ready_;
    Moment started_;
    Moment over_;
    Moment ended_;
    std::optional<Clock::duration> first_key_delay_;
    // Playing time of the matches before the current one.
    std::optional<Clock::duration> earlier_play_;
    Cause cause_ = Cause::caller;
    std::optional<Queue> queue_;
    std::optional<Game> game_;
};

} // namespace eventgamer
