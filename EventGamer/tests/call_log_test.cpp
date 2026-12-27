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

#include "call_log.h"

#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

using namespace eventgamer;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void expectEqual(const std::string &actual, const std::string &expected) {
    if (actual != expected)
        throw std::runtime_error("Expected:\n" + expected + "\nbut got:\n" + actual);
}

// Local times must not depend on where the test runs.
void useCentralEuropeanTime() {
#ifdef _WIN32
    _putenv_s("TZ", "CET-1CEST");
    _tzset();
#else
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
#endif
}

CallRecord::WallClock::time_point utc(std::time_t seconds, std::chrono::milliseconds rest = 0ms) {
    return CallRecord::WallClock::from_time_t(seconds) + rest;
}

constexpr std::time_t evening = 1798402443;  // 2026-12-27 20:14:03 UTC, 21:14:03 local
constexpr std::time_t midnight = 1798412400; // 2026-12-27 23:00:00 UTC, 00:00:00 local
constexpr std::time_t summer = 1782900000;   // 2026-07-01 10:00:00 UTC, 12:00:00 local

const CallRecord::Clock::time_point t0{};

std::string read(const fs::path &file) {
    std::ifstream stream(file, std::ios::binary);
    require(stream.is_open(), "Log file is missing");
    return {std::istreambuf_iterator<char>(stream), {}};
}

// A directory that is removed with everything in it at the end of the test.
class TemporaryDirectory {
  public:
    TemporaryDirectory()
        : path(fs::temp_directory_path() /
               ("eventgamer-call-log-test-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(path);
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    const fs::path path;
};

CallRecord busy(const std::string &number, CallRecord::WallClock::time_point start) {
    CallRecord record({number, ""}, start, t0);
    record.turnedAway();
    return record;
}

void checkJson() {
    CallRecord record({"4502", "Alice"}, utc(evening, 120ms), t0);
    record.queued(3);
    record.queueKeyPressed();
    record.becamePlayer(t0 + 142397ms);
    record.gameReady(t0 + 150s);
    record.gameStarted(t0 + 152004ms);
    record.directionSent(CallRecord::Direction::left);
    record.gameOver(t0 + 218537ms + 999us);
    record.ended(t0 + 221s);
    expectEqual(to_json(record),
                R"({"start": "2026-12-27T21:14:03.120+01:00", "caller": "4502", "name": "Alice", )"
                R"("result": "game_over", "call_s": 221.000, )"
                R"("queue": {"position": 3, "wait_s": 142.397, "keys": 1, "prompts": 0}, )"
                R"("game": {"first_key_s": 2.004, "play_s": 66.533, "up": 0, "down": 0, )"
                R"("left": 1, "right": 0, "other": 0, "ignored": 0}})");

    // Parts the caller never reached are left out.
    expectEqual(to_json(busy("7731", utc(summer, 7ms))),
                R"({"start": "2026-07-01T12:00:00.007+02:00", "caller": "7731", "name": "", )"
                R"("result": "busy"})");

    // Pong adds how many matches the opponent ended.
    CallRecord pong({"4502", ""}, utc(evening), t0);
    pong.setCalled(GameId::pong);
    pong.queued(0);
    pong.becamePlayer(t0 + 10s);
    pong.opponentLeft(t0 + 12s);
    pong.ended(t0 + 20s);
    expectEqual(to_json(pong),
                R"({"start": "2026-12-27T21:14:03.000+01:00", "called": "pong", )"
                R"("caller": "4502", "name": "", "result": "opponent_left", "call_s": 20.000, )"
                R"("queue": {"position": 0, "wait_s": 10.000, "keys": 0, "prompts": 0}, )"
                R"("game": {"up": 0, "down": 0, "left": 0, "right": 0, "other": 0, )"
                R"("ignored": 0, "opponents_left": 1}})");

    CallRecord unavailable({"4502", ""}, utc(evening), t0);
    unavailable.setCalled(GameId::snake);
    unavailable.gameUnavailable(t0);
    unavailable.ended(t0 + 8s);
    expectEqual(to_json(unavailable),
                R"({"start": "2026-12-27T21:14:03.000+01:00", "called": "snake", )"
                R"("caller": "4502", "name": "", "result": "unavailable", "call_s": 8.000})");
}

void checkNames() {
    const auto name = [](const std::string &text) {
        const auto json = to_json(CallRecord({"1", text}, utc(evening), t0));
        const auto begin = json.find("\"name\": ") + 8;
        return json.substr(begin, json.find(", \"result\"") - begin);
    };
    expectEqual(name("J\xC3\xBCrgen \xF0\x9F\x90\x8D"), "\"J\xC3\xBCrgen \xF0\x9F\x90\x8D\"");
    expectEqual(name("a\"b\\c\nd\x7F"), R"("a\"b\\c\u000ad\u007f")");
    expectEqual(name("J\xFCrgen"), R"("J\ufffdrgen")");                     // Latin-1
    expectEqual(name("\xC3"), R"("\ufffd")");                               // cut off
    expectEqual(name("\xC0\xAF"), R"("\ufffd\ufffd")");                     // overlong
    expectEqual(name("\xED\xA0\x80"), R"("\ufffd\ufffd\ufffd")");           // surrogate
    expectEqual(name("\xF4\x90\x80\x80"), R"("\ufffd\ufffd\ufffd\ufffd")"); // too large
}

void checkFiles() {
    const TemporaryDirectory temporary;
    const auto directory = temporary.path / "new" / "logs";
    const auto first_day = directory / "calls-2026-12-27.jsonl";
    const auto second_day = directory / "calls-2026-12-28.jsonl";

    const auto late = busy("1", utc(midnight - 1, 999ms));
    const auto early = busy("2", utc(midnight));
    {
        CallLog log(directory);
        require(fs::exists(log.file(CallRecord::WallClock::now())),
                "Startup did not check the file");
        log.write(early);
        // Arrived before midnight, but ended after the other call.
        log.write(late);
        expectEqual(read(first_day), to_json(late) + '\n');
        expectEqual(read(second_day), to_json(early) + '\n');
    }
    {
        CallLog log(directory); // restart on the same day
        log.write(late);
        expectEqual(read(first_day), to_json(late) + '\n' + to_json(late) + '\n');
        fs::remove_all(directory); // tidied up while running
        log.write(late);
        expectEqual(read(first_day), to_json(late) + '\n');
    }
}

void checkUnusableDirectory() {
    const TemporaryDirectory temporary;
    const auto blocked = temporary.path / "logs";
    std::ofstream(blocked) << "a file, not a directory";
    bool rejected = false;
    try {
        CallLog log(blocked);
    } catch (const std::runtime_error &) {
        rejected = true;
    }
    require(rejected, "Unusable directory was not reported at startup");

    // The same problem later only prints a warning.
    const auto directory = temporary.path / "good";
    CallLog log(directory);
    fs::remove_all(directory);
    std::ofstream(directory) << "a file, not a directory";
    log.write(busy("1", utc(evening)));
}

} // namespace

int main() {
    try {
        useCentralEuropeanTime();
        checkJson();
        checkNames();
        checkFiles();
        checkUnusableDirectory();
        std::cout << "Call log checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
