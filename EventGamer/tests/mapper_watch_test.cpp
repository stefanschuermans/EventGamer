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

#include "mapper_watch.h"

#include <iostream>
#include <stdexcept>

using namespace eventgamer;
using namespace std::chrono_literals;

namespace {

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

} // namespace

int main() {
    try {
        using Change = MapperWatch::Change;
        MapperWatch watch;
        auto now = MapperWatch::Clock::now();
        const auto timeout = MapperWatch::reply_timeout;

        require(!watch.poll(now), "Change without any message");
        watch.replyReceived();
        require(!watch.poll(now), "Reply reported although nothing was wrong");

        watch.stopSent(now);
        watch.replyReceived();
        require(!watch.poll(now + timeout), "Answered stop reported");

        // Further unanswered stops do not extend the wait and are reported once.
        watch.stopSent(now);
        watch.stopSent(now + timeout - 1ms);
        require(!watch.poll(now + timeout - 1ms), "Silence reported early");
        require(watch.poll(now + timeout) == Change::silent, "Silence not reported");
        require(!watch.poll(now + 2 * timeout), "Silence reported again");
        now += 2 * timeout;
        watch.stopSent(now);
        require(!watch.poll(now + timeout), "Continued silence reported again");
        now += timeout;

        watch.replyReceived();
        require(watch.poll(now) == Change::responding, "Recovery not reported");
        require(!watch.poll(now), "Recovery reported again");

        watch.stopSent(now);
        require(watch.poll(now + timeout) == Change::silent, "Second silence not reported");

        // A game that was switched off owes no reply anymore.
        watch.replyReceived();
        require(watch.poll(now) == Change::responding, "Second recovery not reported");
        watch.stopSent(now);
        watch.stopWaiting();
        require(!watch.poll(now + timeout), "Switched-off game reported as silent");
        std::cout << "Mapper watch checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
