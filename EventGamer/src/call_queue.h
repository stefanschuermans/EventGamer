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
// them: the first one gets the game logic, every other one its own queue logic and
// its position, which is the number of calls ahead. A call leaves the line as soon
// as it ends, even while it stays connected until the phone confirms.
// Used on the main thread only, never from inside a logic callback.
class CallQueue {
  public:
    using QueueLogicFactory = std::function<std::shared_ptr<Logic>()>;

    CallQueue(std::shared_ptr<Logic> game_logic, QueueLogicFactory make_queue_logic);
    CallQueue(const CallQueue &) = delete;
    CallQueue &operator=(const CallQueue &) = delete;

    // Puts a newly accepted call at the end of the line and attaches its logic.
    void add(QueueMember &member);
    // Drops calls that ended, hangs up a player or next caller on hold, lets the
    // first caller play and tells the others their positions. Runs on every pass
    // of the main loop.
    void update();
    // Forgets a call without touching it, e.g. before it is destroyed.
    void remove(const QueueMember &member);
    // Forgets every call without touching them.
    void clear() { members_.clear(); }
    std::size_t size() const { return members_.size(); }

  private:
    std::shared_ptr<Logic> game_logic_;
    QueueLogicFactory make_queue_logic_;
    // Oldest call first; erasing keeps the order of the others.
    std::vector<QueueMember *> members_;
};

} // namespace eventgamer
