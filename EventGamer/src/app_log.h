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

#include "game_id.h"
#include "log_file.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace eventgamer {

// Logs the state of EventGamer itself to app-YYYY-MM-DD.jsonl, see DailyLog, so
// quiet times in the call log can be explained. Repeated reports of the same
// connection state are logged once. Used on the main thread only.
//
// A crash cannot log itself. Instead, running.txt holds the last time EventGamer
// was known to run and is removed by a normal stop: if it exists at the next
// start, the previous run ended unexpectedly. Processes must not share a directory.
class AppLog {
  public:
    using Clock = std::chrono::steady_clock;

    static constexpr std::chrono::seconds alive_interval{60};

    // Throws std::runtime_error if the directory is not writable.
    AppLog(std::filesystem::path directory, std::string version, std::string config);

    // EventGamer is ready for calls. Also reports a crash of the previous run.
    void started(unsigned int max_calls, WallClock::time_point time = WallClock::now(),
                 Clock::time_point now = Clock::now()) noexcept;
    // The first of these two ends the run; nothing is logged afterwards.
    void stopped(const std::string &reason, WallClock::time_point time = WallClock::now()) noexcept;
    void failed(const std::string &error, WallClock::time_point time = WallClock::now()) noexcept;

    // The game that is on from now on, or none.
    void switchedTo(const std::optional<GameId> &game,
                    WallClock::time_point time = WallClock::now()) noexcept;

    // Whether calls to the number of this game can reach EventGamer. code is the SIP
    // status, if there is one.
    void sipOnline(GameId called, WallClock::time_point time = WallClock::now()) noexcept;
    void sipOffline(GameId called, unsigned int code, const std::string &reason,
                    WallClock::time_point time = WallClock::now()) noexcept;

    void mapperSilent(WallClock::time_point time = WallClock::now()) noexcept;
    void mapperResponding(WallClock::time_point time = WallClock::now()) noexcept;

    // Call regularly: updates running.txt once per alive_interval.
    void poll(Clock::time_point now = Clock::now(),
              WallClock::time_point time = WallClock::now()) noexcept;

    std::filesystem::path file(WallClock::time_point time) const { return log_.file(time); }
    std::filesystem::path runningFile() const { return directory_ / "running.txt"; }

  private:
    enum class State { starting, running, ended };

    void write(WallClock::time_point time, const std::string &event,
               const JsonObject &details = {}) noexcept;
    void reportCrash(WallClock::time_point time) noexcept;
    void markAlive(WallClock::time_point time) noexcept;
    void end(WallClock::time_point time, const std::string &event,
             const JsonObject &details) noexcept;

    std::filesystem::path directory_;
    std::string version_;
    std::string config_;
    DailyLog log_;
    State state_ = State::starting;
    Clock::time_point next_alive_;
    std::map<GameId, bool> sip_online_; // without an entry, not known yet
};

} // namespace eventgamer
