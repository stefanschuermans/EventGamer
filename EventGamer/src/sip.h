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

#include "config.h"

#include <optional>

namespace eventgamer {

class AppLog;

// Runs on main until a shutdown request, refreshing registration automatically.
// Finished calls are written to the call log, if one is configured. The app log may
// be null; errors that end EventGamer are thrown and left to the caller to log.
void run_sip(const SipConfig &config, const AudioConfig &audio, const OscConfig &osc,
             const QueueConfig &queue, const GameConfig &game,
             const std::optional<CallLogConfig> &call_log_config, AppLog *app_log,
             bool sip_trace = false);

} // namespace eventgamer
