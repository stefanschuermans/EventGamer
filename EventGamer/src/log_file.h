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

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace eventgamer {

using WallClock = std::chrono::system_clock;

// Local time in ISO 8601 with milliseconds and UTC offset, without quotes:
// 2026-12-27T21:14:03.120+01:00
std::string json_timestamp(WallClock::time_point time);

// Quotes and escapes any text, including control characters and invalid UTF-8:
// caller names and error messages come from other devices.
std::string json_string(std::string_view text);

// Builds one JSON object on a single line.
class JsonObject {
  public:
    // The value must already be JSON, such as json_string() or another object.
    void add(std::string_view key, const std::string &value);
    void add(std::string_view key, unsigned int value);
    // Seconds with millisecond precision; left out if the time is unknown.
    void add(std::string_view key,
             const std::optional<std::chrono::steady_clock::duration> &duration);
    // Appends all fields of another object.
    void addAll(const JsonObject &other);
    std::string str() const { return text_.empty() ? "{}" : text_ + '}'; }

  private:
    std::string text_;
};

// Appends lines to one file per local date: <prefix>YYYY-MM-DD.jsonl.
class DailyLog {
  public:
    // Creates the directory if needed. Throws std::runtime_error if today's file
    // cannot be written, so a wrong path is noticed at startup.
    DailyLog(std::filesystem::path directory, std::string prefix);

    // Opens and closes the file each time, which covers midnight, restarts, and
    // files moved away meanwhile. Never throws: problems are printed as warnings.
    void write(WallClock::time_point time, const std::string &line) noexcept;

    // The file for this time.
    std::filesystem::path file(WallClock::time_point time) const;

  private:
    std::filesystem::path directory_;
    std::string prefix_;
};

} // namespace eventgamer
