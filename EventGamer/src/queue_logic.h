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

#include "config.h"
#include "logic.h"

#include <deque>
#include <initializer_list>

namespace eventgamer {

class TimeoutManager;

// One waiting caller: welcome, background music, the position whenever it changes,
// and regular check-ins that ask for a key. Too many unanswered check-ins in a row
// end the call with a goodbye. Check-ins follow a timer, not the sounds, so a call
// whose audio stalls, e.g. on hold, is still dropped.
class QueueLogic final : public Logic {
  public:
    // returning: the caller has just lost their opponent and hears that instead of
    // the welcome.
    QueueLogic(TimeoutManager &timeout_manager, const QueueConfig &config, bool returning = false);
    ~QueueLogic() override;
    QueueLogic(const QueueLogic &) = delete;
    QueueLogic &operator=(const QueueLogic &) = delete;
    void keyPressed(char key) override;
    void clientAttached() override;
    void clientDetaching() override;
    void audioFinished(AudioKey audio) override;
    // Before attaching, only remembers the position for the welcome. At position 0
    // only an opponent is missing, and the caller hears that instead of a number.
    void setQueuePosition(unsigned int position) override;
    void timeoutExpired() override;

  private:
    // Parts of an announcement: queue_welcome or opponent_left, queue_position or
    // waiting_for_opponent, the digits, queue_press_key, queue_goodbye. The digits are
    // worked out only when they are reached, so they always say the latest position.
    enum class Step { welcome, position, digits, press_key, goodbye };

    // Replaces the current announcement, if any.
    void announce(std::initializer_list<Step> steps, bool check_in);
    void playNextStep();
    void startGoodbye();

    QueueConfig config_;
    const bool returning_;
    unsigned int position_ = 0;
    // Steps of the current announcement still to play, after the current sound.
    std::deque<Step> steps_;
    // Digits of the position still to play, after the current sound.
    std::deque<AudioKey> digits_;
    // An announcement is playing; otherwise the background music is.
    bool playing_ = false;
    // The current announcement is a check-in and ends with the key request.
    bool check_in_ = false;
    // The current announcement has begun to say the position.
    bool position_begun_ = false;
    // The current announcement has reached its digits.
    bool digits_spoken_ = false;
    // A check-in asked for a key, and none was pressed since.
    bool request_open_ = false;
    unsigned int missed_ = 0;
    bool goodbye_ = false;
};

} // namespace eventgamer
