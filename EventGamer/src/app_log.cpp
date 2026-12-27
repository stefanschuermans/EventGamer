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

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

namespace eventgamer {

AppLog::AppLog(std::filesystem::path directory, std::string version, std::string config)
    : directory_(std::move(directory)), version_(std::move(version)), config_(std::move(config)),
      log_(directory_, "app-") {}

void AppLog::started(unsigned int max_calls, WallClock::time_point time,
                     Clock::time_point now) noexcept {
    if (state_ != State::starting)
        return;
    state_ = State::running;
    reportCrash(time);
    JsonObject details;
    details.add("version", json_string(version_));
    details.add("config", json_string(config_));
    details.add("max_calls", max_calls);
    write(time, "start", details);
    markAlive(time);
    next_alive_ = now + alive_interval;
}

void AppLog::stopped(const std::string &reason, WallClock::time_point time) noexcept {
    JsonObject details;
    details.add("reason", json_string(reason));
    end(time, "stop", details);
}

void AppLog::failed(const std::string &error, WallClock::time_point time) noexcept {
    const bool running = state_ == State::running;
    JsonObject details;
    if (running)
        details.add("reason", json_string("error"));
    details.add("error", json_string(error));
    end(time, running ? "stop" : "start_failed", details);
}

void AppLog::end(WallClock::time_point time, const std::string &event,
                 const JsonObject &details) noexcept {
    if (state_ == State::ended)
        return;
    write(time, event, details);
    // A start that failed leaves the file alone: it belongs to a crashed run that
    // the next start still has to report, or to an EventGamer that is running.
    if (state_ == State::running) {
        std::error_code error;
        std::filesystem::remove(runningFile(), error);
        if (error) {
            std::cerr << "Warning: Cannot remove " << runningFile().u8string() << ": "
                      << error.message() << std::endl;
        }
    }
    state_ = State::ended;
}

void AppLog::switchedTo(const std::optional<GameId> &game, WallClock::time_point time) noexcept {
    if (state_ != State::running)
        return;
    JsonObject details;
    details.add("game", json_string(game ? name_of(*game) : "none"));
    write(time, "switch", details);
}

void AppLog::sipOnline(GameId called, WallClock::time_point time) noexcept {
    const auto known = sip_online_.find(called);
    if (state_ != State::running || (known != sip_online_.end() && known->second))
        return;
    sip_online_[called] = true;
    JsonObject details;
    details.add("called", json_string(name_of(called)));
    write(time, "sip_online", details);
}

void AppLog::sipOffline(GameId called, unsigned int code, const std::string &reason,
                        WallClock::time_point time) noexcept {
    const auto known = sip_online_.find(called);
    if (state_ != State::running || (known != sip_online_.end() && !known->second))
        return;
    sip_online_[called] = false;
    JsonObject details;
    details.add("called", json_string(name_of(called)));
    if (code != 0)
        details.add("code", code);
    details.add("reason", json_string(reason));
    write(time, "sip_offline", details);
}

void AppLog::mapperSilent(WallClock::time_point time) noexcept {
    if (state_ == State::running)
        write(time, "madmapper_silent");
}

void AppLog::mapperResponding(WallClock::time_point time) noexcept {
    if (state_ == State::running)
        write(time, "madmapper_responding");
}

void AppLog::poll(Clock::time_point now, WallClock::time_point time) noexcept {
    if (state_ != State::running || now < next_alive_)
        return;
    next_alive_ = now + alive_interval;
    markAlive(time);
}

void AppLog::write(WallClock::time_point time, const std::string &event,
                   const JsonObject &details) noexcept {
    JsonObject entry;
    entry.add("time", json_string(json_timestamp(time)));
    entry.add("event", json_string(event));
    entry.addAll(details);
    log_.write(time, entry.str());
}

void AppLog::reportCrash(WallClock::time_point time) noexcept {
    std::ifstream stream(runningFile(), std::ios::binary);
    if (!stream.is_open())
        return;
    std::string last_alive{std::istreambuf_iterator<char>(stream), {}};
    // A power failure can leave an empty or damaged file.
    const bool valid =
        last_alive.size() == json_timestamp(time).size() &&
        std::all_of(last_alive.begin(), last_alive.end(), [](char character) {
            return (character >= '0' && character <= '9') ||
                   std::string_view{"-+:.T"}.find(character) != std::string_view::npos;
        });
    JsonObject details;
    if (valid)
        details.add("last_alive", json_string(last_alive));
    std::cerr << "Warning: The previous run ended unexpectedly"
              << (valid ? ", last known to run at " + last_alive : "") << std::endl;
    write(time, "crash", details);
}

void AppLog::markAlive(WallClock::time_point time) noexcept {
    // Replace the file in one step, so a crash cannot leave half a time in it.
    const auto temporary = directory_ / "running.tmp";
    std::error_code error;
    std::filesystem::create_directories(directory_, error);
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    stream << json_timestamp(time);
    stream.close();
    if (!stream) {
        std::cerr << "Warning: Cannot write " << temporary.u8string() << std::endl;
        return;
    }
    std::filesystem::rename(temporary, runningFile(), error);
    if (error) {
        std::cerr << "Warning: Cannot write " << runningFile().u8string() << ": " << error.message()
                  << std::endl;
    }
}

} // namespace eventgamer
