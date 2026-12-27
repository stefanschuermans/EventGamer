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

#include "game_protocol.h"
#include "game_switch.h"

#include <iostream>
#include <stdexcept>

using namespace eventgamer;

namespace {

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

OSCMessage play(const char *name) { return {GameSwitch::address, {std::string{name}}}; }

} // namespace

int main() {
    try {
        GameSwitch both({GameId::snake, GameId::pong}, GameId::snake);
        require(both.game() == GameId::snake, "Wrong game after the start");
        require(!both.receive(play("snake")), "Repeating the game must change nothing");
        require(both.receive(play("pong")) && both.game() == GameId::pong, "Pong not switched on");
        require(!both.receive(play("pong")), "Repeating the new game must change nothing");
        require(both.receive(play("none")) && !both.game(), "Game not switched off");
        require(!both.receive(play("none")), "Repeating none must change nothing");
        require(both.receive(play("snake")) && both.game() == GameId::snake,
                "Snake not switched on again");

        // Anything else must leave the running game alone.
        require(!both.receive(play("Pong")) && !both.receive(play("")) &&
                    !both.receive(play("tetris")),
                "Unknown name accepted");
        require(!both.receive({GameSwitch::address, {}}), "Message without a name accepted");
        require(!both.receive({GameSwitch::address, {1.0f}}), "Number accepted as a name");
        require(!both.receive({GameSwitch::address, {std::string{"pong"}, 1.0f}}),
                "Extra argument accepted");
        require(both.game() == GameId::snake, "Bad message switched the game");

        GameSwitch snake_only({GameId::snake}, std::nullopt);
        require(!snake_only.game(), "A game is on although none was chosen");
        require(!snake_only.receive(play("pong")) && !snake_only.game(),
                "Switched to a game without a number");
        require(snake_only.receive(play("snake")), "Only game not switched on");
        std::cout << "Game switch checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
