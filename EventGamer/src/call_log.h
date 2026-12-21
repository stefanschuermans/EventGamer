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

#include "call_record.h"
#include "log_file.h"

#include <filesystem>
#include <string>

namespace eventgamer {

// One line of JSON describing the call, without a line break.
std::string to_json(const CallRecord &record);

// Writes finished calls to calls-YYYY-MM-DD.jsonl, see DailyLog. A call belongs to
// the local date it arrived on. Used on the main thread only.
class CallLog {
  public:
    explicit CallLog(std::filesystem::path directory);

    void write(const CallRecord &record) noexcept;

    // The file that a call arriving at this time is written to.
    std::filesystem::path file(CallRecord::WallClock::time_point start) const {
        return log_.file(start);
    }

  private:
    DailyLog log_;
};

} // namespace eventgamer
