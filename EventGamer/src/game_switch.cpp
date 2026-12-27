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

#include "game_switch.h"
#include "game_message.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <utility>
#include <variant>

namespace eventgamer {

GameSwitch::GameSwitch(std::vector<GameId> games, std::optional<GameId> start)
    : games_(std::move(games)), game_(start) {}

bool GameSwitch::receive(const OSCMessage &message) {
    const auto *name = message.arguments.size() == 1
                           ? std::get_if<std::string>(&message.arguments.front())
                           : nullptr;
    const auto game = name ? game_named(*name) : std::nullopt;
    const bool known = game && std::find(games_.begin(), games_.end(), *game) != games_.end();
    if (!known && !(name && *name == name_of(std::optional<GameId>{}))) {
        std::cerr << "Warning: cannot switch the game. Expected " << address << " with one text:";
        for (const auto available : games_)
            std::cerr << ' ' << name_of(available) << ',';
        std::cerr << " or none; received ";
        dump_message(message, std::cerr);
        std::cerr << std::flush;
        return false;
    }
    if (game == game_)
        return false;
    game_ = game;
    return true;
}

const char *name_of(const std::optional<GameId> &game) { return game ? name_of(*game) : "none"; }

} // namespace eventgamer
