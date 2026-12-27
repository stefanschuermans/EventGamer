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

#include "game_message.h"

#include <exception>
#include <iomanip>
#include <iostream>
#include <type_traits>

namespace eventgamer {

void dump_message(const OSCMessage &message, std::ostream &stream) {
    stream << message.address;
    for (const auto &argument : message.arguments) {
        stream << ' ';
        std::visit(
            [&stream](const auto &value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, std::string>) {
                    stream << std::quoted(value);
                } else if constexpr (std::is_same_v<T, bool>) {
                    stream << (value ? "true" : "false");
                } else {
                    stream << value;
                }
            },
            argument);
    }
    stream << '\n';
}

void log_received(const OSCMessage &message) {
    std::cout << "Game OSC message received: ";
    dump_message(message, std::cout);
    std::cout << std::endl;
}

void send_to_game(GameProtocol &protocol, const OSCMessage &message) {
    std::cout << "Sending game OSC message: ";
    dump_message(message, std::cout);
    std::cout << std::endl;
    try {
        protocol.sendMessage(message);
    } catch (const std::exception &error) {
        std::cerr << "Warning: failed to send game OSC message " << message.address << ": "
                  << error.what() << std::endl;
    }
}

} // namespace eventgamer
