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

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace eventgamer {

enum class AddressFamily { ipv4, ipv6, automatic };

struct SipConfig {
    std::string server;
};

// In the order a caller hears them. Optional sounds and those of the other game may
// be missing from AudioConfig::paths.
enum class AudioKey {
    queue_welcome,  // optional, once when joining
    queue_position, // "you are at position", before the number
    digit_0,
    digit_1,
    digit_2,
    digit_3,
    digit_4,
    digit_5,
    digit_6,
    digit_7,
    digit_8,
    digit_9,
    number_10,
    number_11,
    number_12,
    number_13,
    number_14,
    number_15,
    number_16,
    number_17,
    number_18,
    number_19,
    number_20,
    queue_press_key,      // ends every check-in
    queue_music,          // optional, while waiting
    queue_goodbye,        // optional, before hanging up on a silent caller
    waiting_for_opponent, // Pong: instead of the position when only an opponent is missing
    game_starts,          // Snake
    game_starts_left,     // Pong: also says which side the player has
    game_starts_right,
    game_music,    // optional, during the game
    opponent_left, // Pong, optional: before the next match or waiting again
    game_over,
    unavailable, // the other game is on: which number to call instead
    no_game,     // no game is on
};

// All sounds of one game: its own ones, and the shared ones for the rest.
struct AudioConfig {
    std::map<AudioKey, std::filesystem::path> paths;
};

struct OscConfig {
    AddressFamily address_family;
    std::string bind_host;
    std::uint16_t bind_port;
    std::string remote_host;
    std::uint16_t remote_port;
};

// Optional [queue] section; the defaults apply without it.
struct QueueConfig {
    // A waiting caller hears a check-in this often, counted from joining.
    unsigned int check_interval_seconds = 20;
    // Unanswered check-ins in a row before the goodbye and hang-up.
    unsigned int max_missed_checks = 3;
    // Hang up this long after the goodbye started, even if it has not finished.
    unsigned int goodbye_fallback_seconds = 10;
};

// A [snake] or [pong] section: a game and the phone number to play it.
struct GameConfig {
    GameId id = GameId::snake;
    std::string username;
    std::string password; // Loaded from password_file during configuration parsing.
    // Hang up on a player who presses no key for this long, counted from the end of
    // the start announcement and from every key; 0 turns it off.
    unsigned int no_input_timeout_seconds = 20;
    AudioConfig audio;
};

struct CallLogConfig {
    std::filesystem::path directory;
};

struct Config {
    SipConfig sip;
    std::vector<GameConfig> games; // at least one, and each game at most once
    std::optional<GameId> start;   // the game that is on after the start, if any
    OscConfig osc;
    QueueConfig queue;
    std::optional<CallLogConfig> call_log; // calls are not logged without it
};

Config load_config(const std::filesystem::path &filename);

} // namespace eventgamer
