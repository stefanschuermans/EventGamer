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

namespace eventgamer {

class GameProtocol;
class MapperWatch;

// Tells MadMapper when to show a game instead of its idle screen, and when to stop it.
// The game is on screen from the moment its players are known, while they still hear how
// to play, but it only starts with their first direction. Used on the main thread only.
class GameScreen final {
  public:
    GameScreen(GameId game, GameProtocol &protocol, MapperWatch &mapper_watch)
        : game_(game), protocol_(protocol), mapper_watch_(mapper_watch) {}
    // Sends a stop that is still due.
    ~GameScreen() { settle(); }
    GameScreen(const GameScreen &) = delete;
    GameScreen &operator=(const GameScreen &) = delete;

    // The players are there: sends ready, which also replaces the previous game. Never
    // sent again: if it gets lost, the first direction still starts the game.
    void ready();
    // A player has left before the game was over, so a stop is due. started is true once
    // a direction was sent: only then does MadMapper answer the stop with a game over.
    void abandoned(bool started);
    // Sends the stop that is due, unless ready has replaced the game since. Call it once
    // the queue has offered the free seat to the next caller.
    void settle();

  private:
    void send(const char *command);

    const GameId game_;
    GameProtocol &protocol_;
    MapperWatch &mapper_watch_;
    bool stop_due_ = false;
    bool reply_due_ = false;
};

} // namespace eventgamer
