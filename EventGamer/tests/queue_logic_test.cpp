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
#include "client.h"
#include "config.h"
#include "queue_logic.h"
#include "timeout_manager.h"

#include <chrono>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace eventgamer;
using namespace std::chrono_literals;

namespace {

void require(bool condition, const std::string &message) {
    if (!condition)
        throw std::runtime_error(message);
}

// Stands in for ActiveCall: owns the logic, and like setLogic() stops the music
// when the logic changes. Hanging up detaches and destroys the logic.
class FakeCall final : public Client {
  public:
    void playAudio(AudioKey audio) override { played.push_back(audio); }
    void playBackground(AudioKey audio) override { background = audio; }
    void stopBackground() override { background.reset(); }
    void hangUp() override {
        ++hangups;
        call.ended();
        setLogic(nullptr);
    }
    CallRecord &record() override { return call; }

    void setLogic(std::shared_ptr<Logic> next) {
        if (auto previous = logic)
            previous->clientDetach();
        background.reset();
        logic = std::move(next);
        if (auto current = logic)
            current->clientAttach(*this);
    }

    // Sounds played since the given count.
    std::vector<AudioKey> since(std::size_t mark) const {
        return {played.begin() + static_cast<std::ptrdiff_t>(mark), played.end()};
    }

    std::shared_ptr<Logic> logic;
    CallRecord call;
    std::vector<AudioKey> played;
    std::optional<AudioKey> background;
    unsigned int hangups = 0;
};

// Ends the current sound once.
void finish(FakeCall &call) {
    auto logic = call.logic;
    require(logic && !call.played.empty(), "No sound to finish");
    logic->audioFinished(call.played.back());
}

// Ends every sound until the announcement is over.
void finishAll(FakeCall &call) {
    for (int guard = 0; guard < 50 && call.logic; ++guard) {
        const auto before = call.played.size();
        finish(call);
        if (call.played.size() == before)
            return;
    }
}

// Like TimeoutManager::tick(): the logic may be destroyed by the callback.
void expire(FakeCall &call) {
    require(call.logic != nullptr, "No logic to time out");
    call.logic->timeoutExpired();
}

std::shared_ptr<QueueLogic> join(FakeCall &call, TimeoutManager &timeouts,
                                 const QueueConfig &config, unsigned int position) {
    auto logic = std::make_shared<QueueLogic>(timeouts, config);
    logic->setQueuePosition(position);
    call.call.queued(position);
    call.setLogic(logic);
    return logic;
}

// The registered timeout is about this long from now.
void requireTimeout(const TimeoutManager &timeouts, const Logic &logic,
                    TimeoutManager::TimePoint before, std::chrono::seconds expected,
                    const std::string &message) {
    const auto deadline = timeouts.deadline(logic);
    const auto after = std::chrono::steady_clock::now();
    require(deadline && *deadline >= before + expected && *deadline <= after + expected, message);
}

using Sounds = std::vector<AudioKey>;
const auto welcome = AudioKey::queue_welcome;
const auto queue_position = AudioKey::queue_position;
const auto press_key = AudioKey::queue_press_key;
const auto goodbye = AudioKey::queue_goodbye;
const auto waiting_for_opponent = AudioKey::waiting_for_opponent;
const auto opponent_left = AudioKey::opponent_left;
const auto digit_1 = AudioKey::digit_1;
const auto digit_2 = AudioKey::digit_2;
const auto digit_3 = AudioKey::digit_3;
const auto number_12 = AudioKey::number_12;

// Unusual values show that no default or constant is used instead.
const QueueConfig config{37, 3, 4};

void checkJoining(TimeoutManager &timeouts) {
    FakeCall call;
    const auto before = std::chrono::steady_clock::now();
    auto logic = join(call, timeouts, config, 12);
    require(call.played == Sounds{welcome}, "Joining must start with the welcome");
    require(call.background == AudioKey::queue_music, "Queue music not started");
    requireTimeout(timeouts, *logic, before, 37s, "First check-in not timed from joining");
    finishAll(call);
    require(call.played == Sounds{welcome, queue_position, number_12},
            "Welcome must be followed by the position");

    // Leaving the queue stops the music and the check-ins.
    call.setLogic(nullptr);
    require(!call.background, "Music still playing after leaving");
    require(!timeouts.deadline(*logic), "Check-ins still running after leaving");
}

void checkCheckIns(TimeoutManager &timeouts) {
    FakeCall call;
    auto logic = join(call, timeouts, config, 3);
    finishAll(call);

    const auto mark = call.played.size();
    const auto before = std::chrono::steady_clock::now();
    expire(call);
    requireTimeout(timeouts, *logic, before, 37s, "Next check-in not on the configured interval");
    finishAll(call);
    require(call.since(mark) == Sounds{queue_position, digit_3, press_key},
            "Check-in must say the position and ask for a key");
    require(call.call.queue()->prompts == 1, "Check-in not counted");
    require(call.background == AudioKey::queue_music, "Music must continue after a check-in");

    // A key answers; the next check-in is no miss. Three answered check-ins in a
    // row would otherwise end the call.
    for (int round = 0; round < 4; ++round) {
        logic->keyPressed('5');
        finishAll(call);
        expire(call);
        finishAll(call);
    }
    require(call.hangups == 0, "Answered check-ins must not end the call");
    require(call.call.queue()->prompts == 5, "Check-ins counted wrongly");
    call.setLogic(nullptr);
}

void checkMissedCheckIns(TimeoutManager &timeouts) {
    {
        FakeCall call;
        auto logic = join(call, timeouts, config, 2);
        finishAll(call);
        for (int check = 0; check < 3; ++check) {
            expire(call);
            finishAll(call);
        }
        require(call.hangups == 0 && call.played.back() == press_key,
                "Three check-ins come before any goodbye");

        const auto before = std::chrono::steady_clock::now();
        expire(call); // the third one stays unanswered
        require(call.played.back() == goodbye, "Goodbye not played after three misses");
        require(!call.background, "Music must stop for the goodbye");
        requireTimeout(timeouts, *logic, before, 4s, "Goodbye fallback not configured");
        logic->keyPressed('1');
        logic->setQueuePosition(1);
        require(call.played.back() == goodbye && call.hangups == 0,
                "Nothing must interrupt the goodbye");
        logic.reset();
        finish(call);
        require(call.hangups == 1 && !call.logic, "Not hung up after the goodbye");
        require(call.call.result() == CallRecord::Result::queue_timeout,
                "Dropped caller recorded with the wrong result");
        require(call.call.queue()->prompts == 3, "Prompts counted wrongly");
    }
    {
        // The goodbye never finishes, e.g. on hold: the fallback hangs up.
        FakeCall call;
        join(call, timeouts, config, 2);
        for (int check = 0; check < 4; ++check)
            expire(call);
        require(call.played.back() == goodbye, "Goodbye not played after stalled check-ins");
        expire(call);
        require(call.hangups == 1 && !call.logic, "Fallback did not hang up");
    }
    {
        // One allowed miss: the second check-in already says goodbye.
        FakeCall call;
        join(call, timeouts, QueueConfig{37, 1, 4}, 2);
        finishAll(call);
        expire(call);
        finishAll(call);
        require(call.played.back() == press_key, "First check-in missing");
        expire(call);
        require(call.played.back() == goodbye, "max_missed_checks not used");
        finish(call);
        require(call.hangups == 1, "Not hung up after one miss");
    }
}

void checkKeys(TimeoutManager &timeouts) {
    FakeCall call;
    auto logic = join(call, timeouts, QueueConfig{37, 1, 4}, 2);
    finishAll(call);

    // During music a key announces the position.
    auto mark = call.played.size();
    logic->keyPressed('7');
    finishAll(call);
    require(call.since(mark) == Sounds{queue_position, digit_2}, "Key must announce the position");

    // During a check-in it only answers; the check-in goes on.
    mark = call.played.size();
    expire(call);
    logic->keyPressed('7');
    logic->keyPressed('7');
    finishAll(call);
    require(call.since(mark) == Sounds{queue_position, digit_2, press_key},
            "Key must not restart an announcement");
    expire(call);
    finishAll(call);
    require(call.played.back() == press_key && call.hangups == 0,
            "Answered check-in counted as missed");
    require(call.call.queue()->keys == 3, "Keys counted wrongly");
    call.setLogic(nullptr);
}

void checkPositions(TimeoutManager &timeouts) {
    {
        // Callers joining or leaving behind do nothing, not even to the timer.
        FakeCall call;
        auto logic = join(call, timeouts, config, 3);
        finishAll(call);
        const auto deadline = timeouts.deadline(*logic);
        const auto mark = call.played.size();
        logic->setQueuePosition(3);
        require(call.played.size() == mark, "Unchanged position announced");
        require(timeouts.deadline(*logic) == deadline, "Unchanged position moved the check-in");

        // Moving up is announced without a key request and keeps the rhythm.
        logic->setQueuePosition(2);
        finishAll(call);
        require(call.since(mark) == Sounds{queue_position, digit_2}, "Moving up not announced");
        require(timeouts.deadline(*logic) == deadline, "Moving up moved the check-in");
        call.setLogic(nullptr);
    }
    {
        // Before the number, the announcement just says the new position.
        FakeCall call;
        auto logic = join(call, timeouts, config, 4);
        logic->setQueuePosition(3);
        finishAll(call);
        require(call.played == Sounds{welcome, queue_position, digit_3},
                "Welcome must say the latest position once");
        call.setLogic(nullptr);
    }
    {
        // After the number of a check-in, it starts again and still asks for a key.
        FakeCall call;
        auto logic = join(call, timeouts, config, 3);
        finishAll(call);
        const auto mark = call.played.size();
        expire(call);
        finish(call); // queue_position -> digit 3
        logic->setQueuePosition(2);
        finishAll(call);
        require(call.since(mark) ==
                    Sounds{queue_position, digit_3, queue_position, digit_2, press_key},
                "Check-in must restart with the new position");
        call.setLogic(nullptr);
    }
    {
        // A new check-in replaces an announcement in progress.
        FakeCall call;
        join(call, timeouts, config, 1);
        expire(call); // during the welcome
        finishAll(call);
        require(call.played == Sounds{welcome, queue_position, digit_1, press_key},
                "Check-in must replace the welcome");
        call.setLogic(nullptr);
    }
}

// Every position that max_calls allows is one sound; only larger ones are digits.
void checkNumbers(TimeoutManager &timeouts) {
    const auto spoken = [&timeouts](unsigned int position) {
        FakeCall call;
        join(call, timeouts, config, position);
        finishAll(call);
        const auto number = call.since(2); // after welcome and queue_position
        call.setLogic(nullptr);
        return number;
    };
    const Sounds numbers{
        AudioKey::digit_1,   AudioKey::digit_2,   AudioKey::digit_3,   AudioKey::digit_4,
        AudioKey::digit_5,   AudioKey::digit_6,   AudioKey::digit_7,   AudioKey::digit_8,
        AudioKey::digit_9,   AudioKey::number_10, AudioKey::number_11, AudioKey::number_12,
        AudioKey::number_13, AudioKey::number_14, AudioKey::number_15, AudioKey::number_16,
        AudioKey::number_17, AudioKey::number_18, AudioKey::number_19, AudioKey::number_20,
    };
    for (unsigned int position = 1; position <= 20; ++position)
        require(spoken(position) == Sounds{numbers[position - 1]},
                "Position " + std::to_string(position) + " not said as one number");
    require(spoken(21) == Sounds{digit_2, digit_1}, "Position 21 not said digit by digit");
    require(spoken(130) == Sounds{digit_1, digit_3, AudioKey::digit_0},
            "Position 130 not said digit by digit");
}

// Pong: at position 0 only an opponent is missing.
void checkWaitingForOpponent(TimeoutManager &timeouts) {
    {
        FakeCall call;
        auto logic = join(call, timeouts, config, 0);
        finishAll(call);
        require(call.played == Sounds{welcome, waiting_for_opponent},
                "Single caller must hear that an opponent is missing");
        require(call.background == AudioKey::queue_music, "Queue music not started");
        const auto mark = call.played.size();
        expire(call);
        finishAll(call);
        require(call.since(mark) == Sounds{waiting_for_opponent, press_key},
                "Check-in must repeat it and ask for a key");
        logic->keyPressed('5');
        finishAll(call);
        require(call.played.back() == waiting_for_opponent, "Key must repeat it");
        call.setLogic(nullptr);
    }
    {
        // A player whose opponent has left is not welcomed again.
        FakeCall call;
        auto logic = std::make_shared<QueueLogic>(timeouts, config, true);
        logic->setQueuePosition(0);
        call.setLogic(logic);
        finishAll(call);
        require(call.played == Sounds{opponent_left, waiting_for_opponent},
                "Returning player must hear that the opponent has left");
        call.setLogic(nullptr);
    }
    {
        // Position 0 comes up while "you are at position" plays: no number follows.
        FakeCall call;
        auto logic = join(call, timeouts, config, 1);
        finish(call); // welcome -> queue_position
        logic->setQueuePosition(0);
        finishAll(call);
        require(call.played == Sounds{welcome, queue_position, waiting_for_opponent},
                "Announcement must start again without a number");

        // The same the other way round, during a check-in.
        const auto mark = call.played.size();
        expire(call);
        logic->setQueuePosition(2);
        finishAll(call);
        require(call.since(mark) ==
                    Sounds{waiting_for_opponent, queue_position, digit_2, press_key},
                "Check-in must start again with the number");
        call.setLogic(nullptr);
    }
}

} // namespace

int main() {
    try {
        TimeoutManager timeouts;
        checkJoining(timeouts);
        checkCheckIns(timeouts);
        checkMissedCheckIns(timeouts);
        checkKeys(timeouts);
        checkPositions(timeouts);
        checkNumbers(timeouts);
        checkWaitingForOpponent(timeouts);
        std::cout << "Queue logic checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
