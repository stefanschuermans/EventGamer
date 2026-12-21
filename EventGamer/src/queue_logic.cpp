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

#include "queue_logic.h"
#include "timeout_manager.h"

#include <algorithm>
#include <iostream>

namespace eventgamer {

QueueLogic::QueueLogic(TimeoutManager &timeout_manager, const QueueConfig &config)
    : Logic(timeout_manager), config_(config) {}

QueueLogic::~QueueLogic() { timeout_manager_.cancelTimeout(*this); }

void QueueLogic::keyPressed(char) {
    record().queueKeyPressed();
    if (goodbye_)
        return;
    request_open_ = false;
    missed_ = 0;
    // During an announcement the key only answers; otherwise the caller hears
    // the position.
    if (!playing_)
        announce({Step::in_queue, Step::position}, false);
}

void QueueLogic::clientAttached() {
    std::cout << "queue " << position_ << " added" << std::endl;
    request_open_ = false;
    missed_ = 0;
    goodbye_ = false;
    timeout_manager_.registerTimeout(*this, config_.check_interval_seconds);
    announce({Step::welcome, Step::in_queue, Step::position}, false);
    // Waits behind the welcome.
    playBackground(AudioKey::queue_music);
}

void QueueLogic::clientDetaching() {
    std::cout << "queue " << position_ << " leaving" << std::endl;
    playing_ = false;
    steps_.clear();
    digits_.clear();
}

void QueueLogic::audioFinished(AudioKey) {
    if (!playing_)
        return;
    if (goodbye_) {
        // Hanging up detaches this logic from the call, which usually destroys
        // it: return without touching any member afterwards.
        hangUp();
        return;
    }
    playNextStep();
}

void QueueLogic::setQueuePosition(unsigned int position) {
    // Callers joining or leaving behind this caller do not change its position.
    if (position == position_)
        return;
    position_ = position;
    if (!client_ || goodbye_)
        return;
    std::cout << "queue update to position " << position << std::endl;
    if (!playing_) {
        announce({Step::in_queue, Step::position}, false);
    } else if (position_spoken_) {
        // The old number was already spoken: say the new one, and still ask for
        // a key if this is a check-in.
        if (check_in_)
            announce({Step::in_queue, Step::position, Step::press_key}, true);
        else
            announce({Step::in_queue, Step::position}, false);
    }
    // Otherwise the current announcement has yet to reach the position.
}

void QueueLogic::timeoutExpired() {
    if (goodbye_) {
        std::cout << "queue " << position_ << " goodbye did not finish" << std::endl;
        // As in audioFinished(): no member access after hanging up.
        hangUp();
        return;
    }
    timeout_manager_.registerTimeout(*this, config_.check_interval_seconds);
    if (request_open_)
        ++missed_;
    if (missed_ >= config_.max_missed_checks) {
        startGoodbye();
        return;
    }
    request_open_ = true;
    record().queuePromptPlayed();
    announce({Step::in_queue, Step::position, Step::press_key}, true);
}

void QueueLogic::announce(std::initializer_list<Step> steps, bool check_in) {
    steps_.assign(steps.begin(), steps.end());
    digits_.clear();
    check_in_ = check_in;
    position_spoken_ = false;
    playNextStep();
}

void QueueLogic::playNextStep() {
    if (digits_.empty() && !steps_.empty() && steps_.front() == Step::position) {
        steps_.pop_front();
        position_spoken_ = true;
        // Never tell anyone they are at position 0.
        unsigned int position = std::max(position_, 1u);
        while (position != 0) {
            static const AudioKey digit_keys[] = {
                AudioKey::digit_0, AudioKey::digit_1, AudioKey::digit_2, AudioKey::digit_3,
                AudioKey::digit_4, AudioKey::digit_5, AudioKey::digit_6, AudioKey::digit_7,
                AudioKey::digit_8, AudioKey::digit_9,
            };
            digits_.push_front(digit_keys[position % 10]);
            position /= 10;
        }
    }
    if (!digits_.empty()) {
        const auto digit = digits_.front();
        digits_.pop_front();
        playing_ = true;
        playAudio(digit);
        return;
    }
    if (steps_.empty()) {
        // The announcement is over and the background music resumes.
        playing_ = false;
        return;
    }
    const auto step = steps_.front();
    steps_.pop_front();
    playing_ = true;
    switch (step) {
    case Step::welcome:
        playAudio(AudioKey::queue_welcome);
        break;
    case Step::in_queue:
        playAudio(AudioKey::in_queue);
        break;
    case Step::press_key:
        playAudio(AudioKey::queue_press_key);
        break;
    case Step::goodbye:
        playAudio(AudioKey::queue_goodbye);
        break;
    case Step::position:
        break; // handled above
    }
}

void QueueLogic::startGoodbye() {
    std::cout << "queue " << position_ << " timeout" << std::endl;
    goodbye_ = true;
    record().timedOut();
    stopBackground();
    // Hang up even if the goodbye never finishes, e.g. on hold.
    timeout_manager_.registerTimeout(*this, config_.goodbye_fallback_seconds);
    announce({Step::goodbye}, false);
}

} // namespace eventgamer
