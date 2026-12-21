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

#include "call_queue.h"
#include "call_record.h"
#include "logic.h"

#include <algorithm>
#include <iostream>
#include <utility>

namespace eventgamer {

CallQueue::CallQueue(std::shared_ptr<Logic> game_logic, QueueLogicFactory make_queue_logic)
    : game_logic_(std::move(game_logic)), make_queue_logic_(std::move(make_queue_logic)) {}

void CallQueue::add(QueueMember &member) {
    // A call that has just ended must not keep the newcomer from the game.
    update();
    const auto position = static_cast<unsigned int>(members_.size());
    member.record().queued(position);
    members_.push_back(&member);
    if (position == 0) {
        member.setLogic(game_logic_);
        return;
    }
    // Knowing its position before attaching, the queue logic welcomes the
    // caller with the right number.
    auto logic = make_queue_logic_();
    logic->setQueuePosition(position);
    member.setLogic(std::move(logic));
}

void CallQueue::update() {
    // Calls that ended leave the line at once, even before the phone confirms.
    // Detaching a logic the remote side left behind stops a running game.
    for (auto *member : members_) {
        if (!member->inQueue() && member->logic())
            member->setLogic(nullptr);
    }
    members_.erase(std::remove_if(members_.begin(), members_.end(),
                                  [](const QueueMember *member) { return !member->inQueue(); }),
                   members_.end());

    // A call on hold cannot play: neither the player nor the next caller.
    while (!members_.empty() && members_.front()->onHold()) {
        auto &member = *members_.front();
        members_.erase(members_.begin());
        std::cout << "Hanging up the first call in line: it is on hold" << std::endl;
        member.record().onHold();
        member.hangUp();
    }

    if (members_.empty())
        return;
    auto &player = *members_.front();
    if (player.logic() != game_logic_)
        player.setLogic(game_logic_);
    for (std::size_t index = 1; index < members_.size(); ++index) {
        if (const auto &logic = members_[index]->logic())
            logic->setQueuePosition(static_cast<unsigned int>(index));
    }
}

void CallQueue::remove(const QueueMember &member) {
    members_.erase(std::remove(members_.begin(), members_.end(), &member), members_.end());
}

} // namespace eventgamer
