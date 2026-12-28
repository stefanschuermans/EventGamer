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

CallQueue::CallQueue(Seats seats, QueueLogicFactory make_queue_logic)
    : seats_(std::move(seats)), make_queue_logic_(std::move(make_queue_logic)) {}

void CallQueue::add(QueueMember &member) {
    // A call that has just ended must not keep the newcomer from the game.
    update();
    member.record().queued(static_cast<unsigned int>(line_.size()));
    line_.push_back({&member, std::nullopt});
    update();
}

void CallQueue::update() {
    dropEnded();
    hangUpHeld();

    if (canPlay()) {
        // Reserve every seat first: attaching the last logic starts the game.
        for (std::size_t index = 0; index < seats_.logics.size(); ++index) {
            if (!line_[index].seat)
                line_[index].seat = freeSeat();
        }
        for (std::size_t index = 0; index < seats_.logics.size(); ++index) {
            if (!seated(line_[index]))
                line_[index].member->setLogic(seats_.logics[*line_[index].seat]);
        }
    }

    const bool open = seats_.open();
    const bool opponent_missing = open && line_.size() < seats_.logics.size();
    unsigned int position = 0;
    for (const auto &place : line_) {
        const bool returning = seated(place);
        // Without an opponent, a player goes back to waiting.
        if (returning && !opponent_missing)
            continue;
        if (!opponent_missing)
            ++position;
        const auto &logic = place.member->logic();
        if (logic && !returning) {
            logic->setQueuePosition(position);
            continue;
        }
        // Knowing its position before attaching, the queue logic welcomes the
        // caller with the right number.
        auto queue_logic = make_queue_logic_(returning);
        queue_logic->setQueuePosition(position);
        place.member->setLogic(std::move(queue_logic));
    }
    seats_.settled();
}

void CallQueue::dropEnded() {
    // Calls that ended leave the line at once, even before the phone confirms.
    // Detaching a logic the remote side left behind stops a running game.
    for (const auto &place : line_) {
        if (!place.member->inQueue() && place.member->logic())
            place.member->setLogic(nullptr);
    }
    line_.erase(std::remove_if(line_.begin(), line_.end(),
                               [](const Place &place) { return !place.member->inQueue(); }),
                line_.end());
}

void CallQueue::hangUpHeld() {
    // A call on hold cannot play: neither a player nor a caller about to be one.
    std::size_t index = 0;
    while (index < std::min(line_.size(), seats_.logics.size())) {
        auto &member = *line_[index].member;
        if (!member.onHold() || (!seated(line_[index]) && !canPlay())) {
            ++index;
            continue;
        }
        // The next caller moves up to this place and is checked next.
        line_.erase(line_.begin() + static_cast<std::ptrdiff_t>(index));
        std::cout << "Hanging up a call on hold: it is its turn to play" << std::endl;
        member.record().onHold();
        member.hangUp();
    }
}

bool CallQueue::seated(const Place &place) const {
    return place.seat && place.member->logic() == seats_.logics[*place.seat];
}

std::size_t CallQueue::freeSeat() const {
    std::size_t seat = 0;
    while (std::any_of(line_.begin(), line_.end(),
                       [seat](const Place &place) { return place.seat == seat; }))
        ++seat;
    return seat;
}

void CallQueue::dismiss(const LogicFactory &make_logic) {
    dropEnded();
    for (const auto &place : line_)
        place.member->setLogic(make_logic());
    line_.clear();
    seats_.settled();
}

void CallQueue::remove(const QueueMember &member) {
    line_.erase(std::remove_if(line_.begin(), line_.end(),
                               [&member](const Place &place) { return place.member == &member; }),
                line_.end());
}

} // namespace eventgamer
