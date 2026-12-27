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

#include <utility>

namespace eventgamer {
namespace {

const char *name_of(CallRecord::Result result) {
    switch (result) {
    case CallRecord::Result::game_over:
        return "game_over";
    case CallRecord::Result::left_game:
        return "left_game";
    case CallRecord::Result::game_timeout:
        return "game_timeout";
    case CallRecord::Result::never_started:
        return "never_started";
    case CallRecord::Result::start_timeout:
        return "start_timeout";
    case CallRecord::Result::opponent_left:
        return "opponent_left";
    case CallRecord::Result::left_queue:
        return "left_queue";
    case CallRecord::Result::queue_timeout:
        return "queue_timeout";
    case CallRecord::Result::on_hold:
        return "on_hold";
    case CallRecord::Result::unavailable:
        return "unavailable";
    case CallRecord::Result::busy:
        return "busy";
    case CallRecord::Result::shutdown:
        return "shutdown";
    case CallRecord::Result::error:
        return "error";
    }
    return "unknown";
}

} // namespace

std::string to_json(const CallRecord &record) {
    JsonObject call;
    call.add("start", json_string(json_timestamp(record.start())));
    if (const auto &called = record.called())
        call.add("called", json_string(name_of(*called)));
    call.add("caller", json_string(record.caller().number));
    call.add("name", json_string(record.caller().name));
    call.add("result", json_string(name_of(record.result())));
    call.add("call_s", record.callDuration());
    if (const auto &queue = record.queue()) {
        JsonObject object;
        object.add("position", queue->position);
        object.add("wait_s", record.waitDuration());
        object.add("keys", queue->keys);
        object.add("prompts", queue->prompts);
        call.add("queue", object.str());
    }
    if (const auto &game = record.game()) {
        JsonObject object;
        object.add("first_key_s", record.firstKeyDelay());
        object.add("play_s", record.playDuration());
        object.add("up", game->up);
        object.add("down", game->down);
        object.add("left", game->left);
        object.add("right", game->right);
        object.add("other", game->other);
        object.add("ignored", game->ignored);
        if (record.called() == GameId::pong)
            object.add("opponents_left", game->opponents_left);
        call.add("game", object.str());
    }
    return call.str();
}

CallLog::CallLog(std::filesystem::path directory) : log_(std::move(directory), "calls-") {}

void CallLog::write(const CallRecord &record) noexcept {
    log_.write(record.start(), to_json(record));
}

} // namespace eventgamer
