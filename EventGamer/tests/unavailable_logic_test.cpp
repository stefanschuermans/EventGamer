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

#include "game_test_support.h"
#include "unavailable_logic.h"

#include <iostream>

using namespace eventgamer;

int main() {
    try {
        TimeoutManager timeouts;
        const auto limit = static_cast<unsigned int>(UnavailableLogic::time_limit.count());
        {
            FakeClient caller;
            UnavailableLogic logic(timeouts, AudioKey::unavailable);
            const auto start = std::chrono::steady_clock::now();
            attach(logic, caller);
            require(caller.played == std::vector<AudioKey>{AudioKey::unavailable},
                    "Announcement not played");
            require(caller.call.result() == CallRecord::Result::unavailable,
                    "Call recorded with the wrong result");
            require(expiresAfter(timeouts, logic, start, limit), "Time limit not started");
            logic.keyPressed('2');
            logic.setQueuePosition(1);
            require(caller.hangups == 0 && caller.played.size() == 1,
                    "Keys must not cut off the announcement");
            logic.audioFinished(AudioKey::unavailable);
            require(caller.hangups == 1, "Caller not hung up after the announcement");
            detach(caller);
        }
        {
            // A sound that never ends, e.g. on hold, must not keep the line.
            FakeClient caller;
            UnavailableLogic logic(timeouts, AudioKey::no_game);
            attach(logic, caller);
            require(caller.played == std::vector<AudioKey>{AudioKey::no_game},
                    "Wrong announcement played");
            logic.timeoutExpired();
            require(caller.hangups == 1, "Caller not hung up at the time limit");
            detach(caller);
        }
        std::cout << "Unavailable logic checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
