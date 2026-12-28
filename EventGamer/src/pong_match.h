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

#include "game_screen.h"
#include "logic.h"

#include <array>
#include <memory>
#include <vector>

namespace eventgamer {

class GameProtocol;
class MapperWatch;
class TimeoutManager;
struct OSCMessage;

// A Pong match between two callers. Each side is a seat with its own logic, see
// CallQueue. A match begins as soon as both seats are taken, so it never has to
// wait for an opponent. If a player leaves, the match ends; the other one stays
// until the queue finds a new opponent or lets them wait again.
class PongMatch final {
  public:
    enum class Side { left, right };

    // Hangs up on a player who presses no key for this long, counted from the end of
    // both start announcements and from every key; 0 turns it off. Each player has
    // their own countdown.
    PongMatch(GameProtocol &protocol, TimeoutManager &timeout_manager, MapperWatch &mapper_watch,
              unsigned int no_input_timeout_seconds);
    ~PongMatch();
    PongMatch(const PongMatch &) = delete;
    PongMatch &operator=(const PongMatch &) = delete;

    // The seats, left first. Each keeps the match alive.
    static std::vector<std::shared_ptr<Logic>> seats(const std::shared_ptr<PongMatch> &match);
    Logic &seat(Side side) { return seatOn(side); }
    // False from game over until both players have left.
    bool open() const { return state_ != State::over; }
    // See GameScreen.
    void settle() { screen_.settle(); }

  private:
    // MadMapper shows the match from intro on, see GameScreen.
    enum class State {
        incomplete, // fewer than two players
        intro,      // start announcements playing, directions are ignored
        ready,      // waiting for the first direction to start the match
        running,    // directions are forwarded
        over,       // game-over announcements playing, then hang up
    };

    // Passes everything on to the match, together with the side.
    class Seat final : public Logic {
      public:
        Seat(TimeoutManager &timeout_manager, PongMatch &match, Side seat_side)
            : Logic(timeout_manager), side(seat_side), match_(match) {}
        void keyPressed(char key) override { match_.keyPressed(*this, key); }
        void clientAttached() override { match_.playerJoined(*this); }
        void clientDetaching() override { match_.playerLeaving(*this); }
        void audioFinished(AudioKey audio) override { match_.audioFinished(*this, audio); }
        void setQueuePosition(unsigned int) override {}
        void timeoutExpired() override { match_.timeoutExpired(*this); }

        using Logic::hangUp;
        using Logic::playAudio;
        using Logic::playBackground;
        using Logic::record;
        using Logic::stopBackground;

        const Side side;
        bool taken = false;
        bool heard_start = false;
        // The previous match ended because the opponent left: say so first.
        bool lost_opponent = false;

      private:
        PongMatch &match_;
    };

    void keyPressed(Seat &seat, char key);
    void playerJoined(Seat &seat);
    void playerLeaving(Seat &seat);
    void audioFinished(Seat &seat, AudioKey audio);
    void timeoutExpired(Seat &seat);
    void gameOver();

    void playStart(Seat &seat);
    // Starts the player's no-input timeout again, or during the start announcements
    // their limit, unless the timeout is off.
    void restartTimeout(Seat &seat);
    Seat &seatOn(Side side) { return side == Side::left ? seats_[0] : seats_[1]; }

    GameProtocol &protocol_;
    TimeoutManager &timeout_manager_;
    MapperWatch &mapper_watch_;
    GameScreen screen_;
    const unsigned int no_input_timeout_seconds_;
    State state_ = State::incomplete;
    std::array<Seat, 2> seats_;
};

} // namespace eventgamer
