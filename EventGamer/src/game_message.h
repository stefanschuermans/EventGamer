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

#include "game_protocol.h"

#include <iosfwd>

namespace eventgamer {

// Prints the address and the arguments of a message.
void dump_message(const OSCMessage &message, std::ostream &stream);

// Prints a message received from a game.
void log_received(const OSCMessage &message);

// Prints and sends a message to a game. A failure is only printed: UDP gives no
// delivery guarantee anyway, and it must not end the program from a key press or
// timeout callback.
void send_to_game(GameProtocol &protocol, const OSCMessage &message);

} // namespace eventgamer
