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
#include <optional>

namespace eventgamer {

// Notices when MadMapper stops responding. UDP reports no lost messages, but the
// game must answer every stop with a game-over reply, even if no one is playing
// anymore. Other game-over replies count as a sign of life, too.
// Used on the main thread only.
class MapperWatch {
  public:
    using Clock = std::chrono::steady_clock;

    enum class Change { silent, responding };

    static constexpr std::chrono::seconds reply_timeout{5};

    void stopSent(Clock::time_point now = Clock::now());
    void replyReceived();
    // The game was switched off, so it may not answer an earlier stop anymore.
    void stopWaiting() { deadline_.reset(); }

    // Returns each change once. MadMapper is assumed to respond at first.
    std::optional<Change> poll(Clock::time_point now = Clock::now());

  private:
    std::optional<Clock::time_point> deadline_; // set while waiting for a reply
    bool replied_ = false;                      // since the last poll
    bool silent_ = false;
};

} // namespace eventgamer
