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

#include <optional>
#include <vector>

namespace eventgamer {

struct OSCMessage;

// Knows which game is on: at most one of them, because they share the laser.
class GameSwitch {
  public:
    // MadMapper sends this address with the name of a game, or none, as text.
    static constexpr const char *address = "/eventgamer/play";

    GameSwitch(std::vector<GameId> games, std::optional<GameId> start);

    std::optional<GameId> game() const { return game_; }
    // Returns true if the message changed which game is on. Repeating the current
    // one changes nothing, and a message that makes no sense only prints a warning.
    bool receive(const OSCMessage &message);

  private:
    std::vector<GameId> games_;
    std::optional<GameId> game_;
};

// For messages and logs: the name of the game, or none.
const char *name_of(const std::optional<GameId> &game);

} // namespace eventgamer
