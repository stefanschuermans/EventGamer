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

#include "game_screen.h"
#include "logic.h"

namespace eventgamer {

class GameProtocol;
class MapperWatch;
class TimeoutManager;
struct OSCMessage;

// The player's side of Snake.
class GameLogic final : public Logic {
  public:
    // Hangs up on a player who presses no key for this long, counted from the end of
    // the start announcement and from every key; 0 turns it off.
    GameLogic(GameProtocol &protocol, TimeoutManager &timeout_manager, MapperWatch &mapper_watch,
              unsigned int no_input_timeout_seconds);
    ~GameLogic() override;
    GameLogic(const GameLogic &) = delete;
    GameLogic &operator=(const GameLogic &) = delete;
    void keyPressed(char key) override;
    void clientAttached() override;
    void clientDetaching() override;
    void audioFinished(AudioKey audio) override;
    void setQueuePosition(unsigned int position) override;
    void timeoutExpired() override;
    // See GameScreen.
    void settle() { screen_.settle(); }

  private:
    // State of the attached player's game. MadMapper shows it from intro on, see
    // GameScreen, but game-over replies are accepted only while running.
    enum class State {
        no_player, // no client attached
        intro,     // game-start announcement playing, directions are ignored
        ready,     // waiting for the first direction to start the game
        running,   // directions are forwarded
        over,      // game-over announcement playing, then hang up
    };

    void onGameOver();
    // Starts the no-input timeout again, or during the start announcement its limit,
    // unless the timeout is off.
    void restartTimeout();
    void sendMessage(const OSCMessage &message);
    void sendUp();
    void sendDown();
    void sendLeft();
    void sendRight();

    GameProtocol &protocol_;
    MapperWatch &mapper_watch_;
    GameScreen screen_;
    const unsigned int no_input_timeout_seconds_;

    State state_;
};

} // namespace eventgamer
