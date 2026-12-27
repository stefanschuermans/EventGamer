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

#include <initializer_list>
#include <optional>
#include <string_view>

namespace eventgamer {

// The games EventGamer can control. Each has its own phone number.
enum class GameId { snake, pong };

// As written in the config, the logs and the switch message.
inline const char *name_of(GameId game) { return game == GameId::pong ? "pong" : "snake"; }

inline std::optional<GameId> game_named(std::string_view name) {
    for (const auto game : {GameId::snake, GameId::pong}) {
        if (name == name_of(game))
            return game;
    }
    return std::nullopt;
}

// MadMapper sends this address when the game has ended.
inline const char *game_over_address(GameId game) {
    return game == GameId::pong ? "/pong_reply/game_over" : "/snake_reply/game_over";
}

} // namespace eventgamer
