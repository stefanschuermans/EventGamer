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

#include "client.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace eventgamer {

class Logic;

// A call as the queue sees it: implemented by ActiveCall, and by fakes in tests.
class QueueMember : public Client {
  public:
    // False as soon as either side has ended the call, before the phone confirms.
    virtual bool inQueue() const = 0;
    // The phone has put the call on hold.
    virtual bool onHold() const = 0;
    virtual const std::shared_ptr<Logic> &logic() const = 0;
    // Detaches the current logic, if any, then attaches the new one, if any.
    virtual void setLogic(std::shared_ptr<Logic> logic) = 0;
};

// Decides who plays and who waits. Keeps the calls in arrival order without owning
// them. A game has one seat for each player it needs: one for Snake, two for Pong.
// The first calls in line get the seats as soon as there are enough of them for a
// game; every other one gets its own queue logic and its position among the waiting
// calls. Position 0 means that only an opponent is missing.
// A call leaves the line as soon as it ends, even while it stays connected until the
// phone confirms. Used on the main thread only, never from inside a logic callback.
class CallQueue {
  public:
    struct Seats {
        // The logic of each seat; a call plays while it has one of them.
        std::vector<std::shared_ptr<Logic>> logics;
        // False while players hear the end of their game: the others keep waiting,
        // so nobody is seated next to a player who is about to be hung up.
        std::function<bool()> open = [] { return true; };
        // Called whenever the seats have been given out, so a game can tell a player
        // who was replaced at once from one who leaves an empty seat.
        std::function<void()> settled = [] {};
    };
    // returning is true for a player whose opponent left with nobody else waiting.
    using QueueLogicFactory = std::function<std::shared_ptr<Logic>(bool returning)>;
    using LogicFactory = std::function<std::shared_ptr<Logic>()>;

    CallQueue(Seats seats, QueueLogicFactory make_queue_logic);
    CallQueue(const CallQueue &) = delete;
    CallQueue &operator=(const CallQueue &) = delete;

    // Puts a newly accepted call at the end of the line and attaches its logic.
    void add(QueueMember &member);
    // Drops calls that ended, hangs up players and next callers on hold, gives free
    // seats to the first calls in line and tells the others their positions. Runs on
    // every pass of the main loop.
    void update();
    // Ends the game and empties the line: every call gets a new logic instead.
    void dismiss(const LogicFactory &make_logic);
    // Forgets a call without touching it, e.g. before it is destroyed.
    void remove(const QueueMember &member);
    // Forgets every call without touching them.
    void clear() { line_.clear(); }
    std::size_t size() const { return line_.size(); }

  private:
    struct Place {
        QueueMember *member;
        // Index of the seat. Kept while waiting for a new opponent, so a player
        // stays on the same side.
        std::optional<std::size_t> seat;
    };

    void dropEnded();
    void hangUpHeld();
    // Enough calls for a game, and the previous one is completely over.
    bool canPlay() const { return seats_.open() && line_.size() >= seats_.logics.size(); }
    bool seated(const Place &place) const;
    std::size_t freeSeat() const;

    Seats seats_;
    QueueLogicFactory make_queue_logic_;
    // Oldest call first; erasing keeps the order of the others.
    std::vector<Place> line_;
};

} // namespace eventgamer
