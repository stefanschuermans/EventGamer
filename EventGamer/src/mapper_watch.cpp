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

namespace eventgamer {

void MapperWatch::stopSent(Clock::time_point now) {
    // Keep waiting since the first unanswered stop.
    if (!deadline_)
        deadline_ = now + reply_timeout;
}

void MapperWatch::replyReceived() {
    deadline_.reset();
    replied_ = true;
}

std::optional<MapperWatch::Change> MapperWatch::poll(Clock::time_point now) {
    if (replied_) {
        replied_ = false;
        if (silent_) {
            silent_ = false;
            return Change::responding;
        }
    }
    if (deadline_ && now >= *deadline_) {
        deadline_.reset();
        if (!silent_) {
            silent_ = true;
            return Change::silent;
        }
    }
    return std::nullopt;
}

} // namespace eventgamer
