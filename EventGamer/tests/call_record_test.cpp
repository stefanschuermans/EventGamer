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

#include "call_record.h"

#include <iostream>
#include <stdexcept>
#include <string>

using namespace eventgamer;
using namespace std::chrono_literals;

namespace {

using Result = CallRecord::Result;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void expectCaller(const std::string &address, const std::string &number, const std::string &name) {
    const auto caller = parse_caller(address);
    if (caller.number != number || caller.name != name) {
        throw std::runtime_error("Parsed " + address + " as number '" + caller.number +
                                 "' and name '" + caller.name + "'");
    }
}

void checkCallers() {
    expectCaller("\"Alice\" <sip:4502@example.org>", "4502", "Alice");
    expectCaller("Alice B. <sip:4502@example.org>", "4502", "Alice B.");
    expectCaller("<sip:4502@example.org:5060;transport=udp>", "4502", "");
    expectCaller("sip:4502@example.org", "4502", "");
    expectCaller("SIPS:4502@example.org", "4502", "");
    expectCaller("sip:4502:secret@example.org", "4502", "");
    expectCaller("tel:+49301234;phone-context=x", "+49301234", "");
    expectCaller("<sip:%2B49301234@example.org>", "+49301234", "");
    expectCaller("\"A \\\"B\\\" <C>\" <sip:1@example.org>", "1", "A \"B\" <C>");
    expectCaller("sip:example.org", "example.org", "");
    expectCaller("\"never closed", "", "never closed");
    expectCaller("<sip:%4", "%4", "");
    expectCaller("", "", "");
}

const CallRecord::Clock::time_point t0{};

CallRecord waiting(unsigned int position = 2) {
    CallRecord record({"4502", "Alice"}, {}, t0);
    record.queued(position);
    return record;
}

CallRecord playing() {
    auto record = waiting();
    record.becamePlayer(t0 + 60s);
    record.gameReady(t0 + 65s);
    record.gameStarted(t0 + 67s);
    return record;
}

void checkFullGame() {
    auto record = waiting();
    record.queueKeyPressed();
    record.queuePromptPlayed();
    record.queuePromptPlayed();
    record.becamePlayer(t0 + 60s);
    record.directionIgnored();
    record.gameReady(t0 + 65s);
    record.otherKeyPressed();
    record.gameStarted(t0 + 67s);
    record.directionSent(CallRecord::Direction::up);
    record.directionSent(CallRecord::Direction::up);
    record.directionSent(CallRecord::Direction::down);
    record.directionSent(CallRecord::Direction::left);
    record.directionSent(CallRecord::Direction::right);
    record.gameOver(t0 + 100s);
    record.directionIgnored();
    record.ended(t0 + 103s);
    record.ended(t0 + 110s); // the disconnect event after our own hang-up

    require(record.result() == Result::game_over, "Finished game has the wrong result");
    require(record.callDuration() == 103s, "Second end changed the call duration");
    require(record.waitDuration() == 60s, "Wrong waiting time");
    require(record.firstKeyDelay() == 2s, "Wrong time to the first direction");
    require(record.playDuration() == 33s, "Playing time must end with the game");
    require(record.queue()->position == 2 && record.queue()->keys == 1 &&
                record.queue()->prompts == 2,
            "Wrong queue counts");
    require(record.game()->up == 2 && record.game()->down == 1 && record.game()->left == 1 &&
                record.game()->right == 1 && record.game()->other == 1 &&
                record.game()->ignored == 2,
            "Wrong key counts");
}

void checkResults() {
    {
        auto record = playing();
        record.ended(t0 + 80s);
        require(record.result() == Result::left_game, "Hang-up while playing");
        require(record.playDuration() == 13s, "Playing time must end with the call");
    }
    {
        auto record = playing();
        record.timedOut();
        record.ended(t0 + 87s);
        require(record.result() == Result::game_timeout, "Timeout while playing");
    }
    {
        auto record = playing();
        record.gameOver(t0 + 70s);
        record.timedOut(); // a long game-over announcement outlasts the input timeout
        record.ended(t0 + 90s);
        require(record.result() == Result::game_over, "Timeout after the game");
    }
    {
        auto record = waiting();
        record.becamePlayer(t0 + 60s);
        record.ended(t0 + 62s);
        require(record.result() == Result::never_started, "Hang-up before the game");
        require(!record.firstKeyDelay() && !record.playDuration(), "Times of a missing game");
        require(record.game().has_value(), "Player without game counts");
    }
    {
        auto record = waiting();
        record.becamePlayer(t0 + 60s);
        record.timedOut();
        record.ended(t0 + 80s);
        require(record.result() == Result::start_timeout, "Timeout before the game");
    }
    {
        auto record = waiting();
        record.ended(t0 + 30s);
        require(record.result() == Result::left_queue, "Hang-up in the queue");
        require(record.waitDuration() == 30s, "Waiting must end with the call");
        require(!record.game(), "Game counts for a caller who never played");
    }
    {
        auto record = waiting();
        record.timedOut();
        record.ended(t0 + 80s);
        require(record.result() == Result::queue_timeout, "Timeout in the queue");
    }
    {
        auto record = waiting();
        record.onHold();
        record.ended(t0 + 80s);
        require(record.result() == Result::on_hold, "On hold when it was the caller's turn");
    }
    {
        auto record = playing();
        record.onHold();
        record.ended(t0 + 75s);
        require(record.result() == Result::on_hold, "On hold while playing");
    }
    {
        auto record = playing();
        record.gameOver(t0 + 70s);
        record.onHold(); // during the game-over announcement
        record.ended(t0 + 72s);
        require(record.result() == Result::game_over, "Hold after the game");
    }
    {
        CallRecord record({"4502", ""}, {}, t0);
        record.turnedAway();
        require(record.result() == Result::busy, "Busy signal");
        require(!record.callDuration() && !record.queue() && !record.game(),
                "A caller who was turned away has no call data");
    }
    {
        auto record = playing();
        record.shutDown();
        record.ended(t0 + 70s);
        require(record.result() == Result::shutdown, "Shutdown while playing");
    }
    {
        auto record = waiting();
        record.ended(t0 + 30s);
        record.shutDown(); // the call had already ended
        require(record.result() == Result::left_queue, "Shutdown after the call");
    }
    {
        auto record = playing();
        record.directionSent(CallRecord::Direction::up);
        record.gameOver(t0 + 90s);
        record.ended(t0 + 92s);
        record.becamePlayer(t0 + 93s); // attached again before the call is removed
        record.gameReady(t0 + 94s);
        record.gameStarted(t0 + 95s);
        record.directionSent(CallRecord::Direction::up);
        record.otherKeyPressed();
        require(record.result() == Result::game_over && record.waitDuration() == 60s &&
                    record.playDuration() == 23s && record.game()->up == 1 &&
                    record.game()->other == 0,
                "Record changed after the end of the call");
    }
    {
        auto record = waiting();
        record.failed();
        record.ended(t0);
        require(record.result() == Result::error, "Technical failure");
    }
}

} // namespace

int main() {
    try {
        checkCallers();
        checkFullGame();
        checkResults();
        std::cout << "Call record checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
