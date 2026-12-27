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

#include "app_log.h"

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

std::string read(const fs::path &file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream.is_open())
        throw std::runtime_error("Missing file " + file.u8string());
    return {std::istreambuf_iterator<char>(stream), {}};
}

void expectFile(const fs::path &file, const std::string &expected) {
    const auto actual = read(file);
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

class TemporaryDirectory {
  public:
    TemporaryDirectory()
        : path(fs::temp_directory_path() /
               ("eventgamer-app-log-test-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {}
    ~TemporaryDirectory() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    const fs::path path;
};

const auto evening = WallClock::from_time_t(1798402443); // 2026-12-27 21:14:03 local
const AppLog::Clock::time_point t0{};

AppLog open(const fs::path &directory) { return {directory, "1.0 abc", "test.toml"}; }

std::string line(const std::string &time, const std::string &rest) {
    return "{\"time\": \"2026-12-27T" + time + "+01:00\", \"event\": " + rest + "}\n";
}

const std::string start_details =
    R"("start", "version": "1.0 abc", "config": "test.toml", "max_calls": 20)";

void checkNormalRun() {
    const TemporaryDirectory temporary;
    auto log = open(temporary.path);
    const auto file = log.file(evening);
    log.sipOnline(GameId::snake, evening); // before the start: ignored
    log.poll(t0, evening);
    require(!fs::exists(log.runningFile()), "Marked as running before the start");

    log.started(20, evening, t0);
    expectFile(log.runningFile(), "2026-12-27T21:14:03.000+01:00");
    log.poll(t0 + AppLog::alive_interval - 1ms, evening + 59s);
    expectFile(log.runningFile(), "2026-12-27T21:14:03.000+01:00");
    log.poll(t0 + AppLog::alive_interval, evening + 60s);
    expectFile(log.runningFile(), "2026-12-27T21:15:03.000+01:00");

    // Retries and refreshes repeat the same state: logged once.
    log.sipOffline(GameId::snake, 0, "Network is \"down\"", evening + 1s);
    log.sipOffline(GameId::snake, 503, "Service Unavailable", evening + 2s);
    log.sipOnline(GameId::snake, evening + 3s);
    log.sipOnline(GameId::snake, evening + 4s);
    log.sipOffline(GameId::snake, 503, "Service Unavailable", evening + 5s);
    log.mapperSilent(evening + 6s);
    log.mapperResponding(evening + 7s);
    log.stopped("SIGINT", evening + 8s);
    log.failed("too late", evening + 9s);
    log.sipOnline(GameId::snake, evening + 9s);
    log.poll(t0 + 1h, evening + 1h);
    require(!fs::exists(log.runningFile()), "Still marked as running after the stop");
    const auto first_run =
        line("21:14:03.000", start_details) +
        line("21:14:04.000",
             R"("sip_offline", "called": "snake", "reason": "Network is \"down\"")") +
        line("21:14:06.000", R"("sip_online", "called": "snake")") +
        line("21:14:08.000",
             R"("sip_offline", "called": "snake", "code": 503, "reason": "Service Unavailable")") +
        line("21:14:09.000", R"("madmapper_silent")") +
        line("21:14:10.000", R"("madmapper_responding")") +
        line("21:14:11.000", R"("stop", "reason": "SIGINT")");
    expectFile(file, first_run);

    // A normal stop is not reported as a crash by the next run.
    auto next = open(temporary.path);
    next.started(20, evening + 10s, t0);
    next.failed("SIP error: lost", evening + 11s);
    require(!fs::exists(next.runningFile()), "Still marked as running after an error");
    expectFile(
        file, first_run + line("21:14:13.000", start_details) +
                  line("21:14:14.000", R"("stop", "reason": "error", "error": "SIP error: lost")"));
}

void checkGames() {
    const TemporaryDirectory temporary;
    auto log = open(temporary.path);
    log.switchedTo(GameId::snake, evening); // before the start: ignored
    log.started(20, evening, t0);
    log.switchedTo(GameId::snake, evening);
    // The numbers go online and offline independently.
    log.sipOnline(GameId::snake, evening + 1s);
    log.sipOnline(GameId::pong, evening + 2s);
    log.sipOffline(GameId::pong, 503, "Service Unavailable", evening + 3s);
    log.sipOnline(GameId::snake, evening + 4s);
    log.switchedTo(GameId::pong, evening + 5s);
    log.switchedTo(std::nullopt, evening + 6s);
    expectFile(log.file(evening),
               line("21:14:03.000", start_details) +
                   line("21:14:03.000", R"("switch", "game": "snake")") +
                   line("21:14:04.000", R"("sip_online", "called": "snake")") +
                   line("21:14:05.000", R"("sip_online", "called": "pong")") +
                   line("21:14:06.000", R"("sip_offline", "called": "pong", "code": 503, )"
                                        R"("reason": "Service Unavailable")") +
                   line("21:14:08.000", R"("switch", "game": "pong")") +
                   line("21:14:09.000", R"("switch", "game": "none")"));
}

void checkCrash() {
    const TemporaryDirectory temporary;
    {
        auto crashed = open(temporary.path);
        crashed.started(20, evening, t0);
        crashed.poll(t0 + 60s, evening + 60s);
    }
    // A start that fails must not hide the crash from the next one.
    auto failing = open(temporary.path);
    failing.failed("Cannot bind", evening + 70s);
    auto next = open(temporary.path);
    next.started(20, evening + 80s, t0);
    const auto expected =
        line("21:14:03.000", start_details) +
        line("21:15:13.000", R"("start_failed", "error": "Cannot bind")") +
        line("21:15:23.000", R"("crash", "last_alive": "2026-12-27T21:15:03.000+01:00")") +
        line("21:15:23.000", start_details);
    expectFile(next.file(evening), expected);

    // A power failure can damage the file: still a crash, but at an unknown time.
    for (const std::string damaged : {"", "2026-12-27T21:15:03.\"00+01:00"}) {
        std::ofstream(next.runningFile(), std::ios::binary) << damaged;
        auto after = open(temporary.path);
        fs::remove(after.file(evening));
        after.started(20, evening, t0);
        expectFile(after.file(evening),
                   line("21:14:03.000", R"("crash")") + line("21:14:03.000", start_details));
    }
}

void checkProblems() {
    const TemporaryDirectory temporary;
    auto log = open(temporary.path);
    log.started(20, evening, t0);
    fs::remove_all(temporary.path); // tidied up while running
    log.poll(t0 + 60s, evening + 60s);
    expectFile(log.runningFile(), "2026-12-27T21:15:03.000+01:00");
    fs::remove_all(temporary.path);
    std::ofstream(temporary.path) << "a file, not a directory";
    log.poll(t0 + 120s, evening + 120s); // only prints warnings
    log.stopped("SIGINT", evening + 121s);
}

} // namespace

int main() {
    try {
        useCentralEuropeanTime();
        checkNormalRun();
        checkGames();
        checkCrash();
        checkProblems();
        std::cout << "App log checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
