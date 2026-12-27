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

#include "config.h"

#include <toml++/toml.hpp>

#include <algorithm>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace eventgamer {
namespace {

struct Sound {
    std::string_view name;
    bool required = true;
    // Only this game uses the sound; otherwise every game does.
    std::optional<GameId> only = std::nullopt;
};

const std::map<AudioKey, Sound> sounds{
    {AudioKey::queue_welcome, {"queue_welcome", false}},
    {AudioKey::queue_position, {"queue_position"}},
    {AudioKey::digit_0, {"digit_0"}},
    {AudioKey::digit_1, {"digit_1"}},
    {AudioKey::digit_2, {"digit_2"}},
    {AudioKey::digit_3, {"digit_3"}},
    {AudioKey::digit_4, {"digit_4"}},
    {AudioKey::digit_5, {"digit_5"}},
    {AudioKey::digit_6, {"digit_6"}},
    {AudioKey::digit_7, {"digit_7"}},
    {AudioKey::digit_8, {"digit_8"}},
    {AudioKey::digit_9, {"digit_9"}},
    {AudioKey::number_10, {"number_10"}},
    {AudioKey::number_11, {"number_11"}},
    {AudioKey::number_12, {"number_12"}},
    {AudioKey::number_13, {"number_13"}},
    {AudioKey::number_14, {"number_14"}},
    {AudioKey::number_15, {"number_15"}},
    {AudioKey::number_16, {"number_16"}},
    {AudioKey::number_17, {"number_17"}},
    {AudioKey::number_18, {"number_18"}},
    {AudioKey::number_19, {"number_19"}},
    {AudioKey::number_20, {"number_20"}},
    {AudioKey::queue_press_key, {"queue_press_key"}},
    {AudioKey::queue_music, {"queue_music", false}},
    {AudioKey::queue_goodbye, {"queue_goodbye", false}},
    {AudioKey::waiting_for_opponent, {"waiting_for_opponent", true, GameId::pong}},
    {AudioKey::game_starts, {"game_starts", true, GameId::snake}},
    {AudioKey::game_starts_left, {"game_starts_left", true, GameId::pong}},
    {AudioKey::game_starts_right, {"game_starts_right", true, GameId::pong}},
    {AudioKey::game_music, {"game_music", false}},
    {AudioKey::opponent_left, {"opponent_left", false, GameId::pong}},
    {AudioKey::game_over, {"game_over"}},
    {AudioKey::unavailable, {"unavailable"}}, // only required with two games
    {AudioKey::no_game, {"no_game"}},
};

void check_keys(const toml::table &table, std::initializer_list<std::string_view> allowed,
                std::string_view section) {
    for (const auto &[key, value] : table) {
        (void)value;
        bool known = false;
        for (const auto candidate : allowed) {
            if (key.str() == candidate) {
                known = true;
                break;
            }
        }
        if (!known) {
            throw std::runtime_error(
                "Unknown configuration key: " +
                (section.empty() ? std::string{} : std::string{section} + ".") +
                std::string{key.str()});
        }
    }
}

const toml::table &require_section(const toml::table &root, std::string_view name) {
    const auto *section = root[name].as_table();
    if (!section) {
        throw std::runtime_error("Required configuration section: " + std::string{name});
    }
    return *section;
}

std::string require_string(const toml::table &table, std::string_view section,
                           std::string_view key) {
    const auto value = table[key].value<std::string>();
    if (!value || value->empty()) {
        throw std::runtime_error(std::string{section} + "." + std::string{key} +
                                 " must be a nonempty string");
    }
    return *value;
}

std::uint16_t require_port(const toml::table &table, std::string_view key) {
    const auto *integer = table[key].as_integer();
    if (!integer || integer->get() < 1 || integer->get() > 65535) {
        throw std::runtime_error("osc." + std::string{key} +
                                 " must be an integer between 1 and 65535");
    }
    return static_cast<std::uint16_t>(integer->get());
}

unsigned int optional_integer(const toml::table &table, std::string_view section,
                              std::string_view key, unsigned int min, unsigned int max,
                              unsigned int fallback) {
    if (!table.contains(key)) {
        return fallback;
    }
    const auto *integer = table[key].as_integer();
    if (!integer || integer->get() < min || integer->get() > max) {
        throw std::runtime_error(std::string{section} + "." + std::string{key} +
                                 " must be an integer between " + std::to_string(min) + " and " +
                                 std::to_string(max));
    }
    return static_cast<unsigned int>(integer->get());
}

std::string read_password(const std::filesystem::path &base, const toml::table &table,
                          const std::string &section) {
    const auto relative = std::filesystem::u8path(require_string(table, section, "password_file"));
    const auto name = section + ".password_file";
    if (relative.has_root_path()) {
        throw std::runtime_error(name + " must be a relative path");
    }
    std::ifstream file((base / relative).lexically_normal(), std::ios::binary);
    if (!file.is_open()) {
        throw std::runtime_error("Cannot open " + name);
    }
    std::string password;
    std::getline(file, password);
    if (file.bad() || (file.fail() && !file.eof())) {
        throw std::runtime_error("Cannot read " + name);
    }
    // Accept an optional LF or CRLF terminator without trimming password spaces.
    if (!file.eof() && !password.empty() && password.back() == '\r') {
        password.pop_back();
    }
    if (password.empty()) {
        throw std::runtime_error(name + " must contain a nonempty password");
    }
    if (file.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error(name + " must contain exactly one line");
    }
    if (file.bad()) {
        throw std::runtime_error("Cannot read " + name);
    }
    return password;
}

// Before every game had its own section, there was only Snake.
void reject_old_layout(const toml::table &root) {
    const auto *sip = root["sip"].as_table();
    if (root.contains("game") ||
        (sip && (sip->contains("username") || sip->contains("password_file")))) {
        throw std::runtime_error(
            "This configuration has the old layout. Move sip.username, sip.password_file and "
            "game.no_input_timeout_seconds to a new section [snake], and add the sound "
            "audio.no_game; see example_configs/simple.toml");
    }
}

// Reads the sounds of an [audio] section, which is shared if it belongs to no game.
std::map<AudioKey, std::filesystem::path> read_sounds(const toml::table &audio,
                                                      const std::string &section,
                                                      std::optional<GameId> game,
                                                      const std::filesystem::path &base) {
    std::map<AudioKey, std::filesystem::path> paths;
    for (const auto &[key, value] : audio) {
        (void)value;
        const auto name = std::string{key.str()};
        // Renamed: tell older configs what to change.
        if (name == "in_queue") {
            throw std::runtime_error(section + ".in_queue is now called " + section +
                                     ".queue_position");
        }
        const auto sound = std::find_if(sounds.begin(), sounds.end(), [&name](const auto &entry) {
            return entry.second.name == name;
        });
        if (sound == sounds.end()) {
            throw std::runtime_error("Unknown configuration key: " + section + "." + name);
        }
        if (const auto only = sound->second.only; game && only && only != game) {
            throw std::runtime_error(section + "." + name + " is a sound of the other game, " +
                                     name_of(*only));
        }
        const auto path = std::filesystem::u8path(require_string(audio, section, name));
        paths.emplace(sound->first, (path.is_absolute() ? path : base / path).lexically_normal());
    }
    return paths;
}

GameConfig read_game(const toml::table &root, GameId id,
                     const std::map<AudioKey, std::filesystem::path> &shared, bool only_game,
                     const std::filesystem::path &base) {
    const std::string section = name_of(id);
    const auto &table = require_section(root, section);
    check_keys(table, {"username", "password_file", "no_input_timeout_seconds", "audio"}, section);
    GameConfig game;
    game.id = id;
    game.username = require_string(table, section, "username");
    game.password = read_password(base, table, section);
    game.no_input_timeout_seconds = optional_integer(table, section, "no_input_timeout_seconds", 0,
                                                     600, game.no_input_timeout_seconds);

    const auto audio_section = section + ".audio";
    if (table.contains("audio")) {
        const auto *audio = table["audio"].as_table();
        if (!audio) {
            throw std::runtime_error(audio_section + " must be a section");
        }
        game.audio.paths = read_sounds(*audio, audio_section, id, base);
    }
    // The game's own sounds come first: insert() keeps them.
    game.audio.paths.insert(shared.begin(), shared.end());
    for (const auto &[key, sound] : sounds) {
        if (sound.only && sound.only != id) {
            game.audio.paths.erase(key);
            continue;
        }
        // Without a second game, no caller can be sent to it.
        const bool required = sound.required && !(only_game && key == AudioKey::unavailable);
        if (required && game.audio.paths.count(key) == 0) {
            throw std::runtime_error("Missing sound: " + audio_section + "." +
                                     std::string{sound.name} + ", or audio." +
                                     std::string{sound.name} + " for every game");
        }
    }
    return game;
}

std::optional<GameId> read_start(const toml::table &root, const std::vector<GameConfig> &games) {
    if (root.contains("games")) {
        const auto &table = require_section(root, "games");
        check_keys(table, {"start"}, "games");
        const auto name = require_string(table, "games", "start");
        if (name == "none") {
            return std::nullopt;
        }
        for (const auto &game : games) {
            if (name == name_of(game.id)) {
                return game.id;
            }
        }
        throw std::runtime_error("games.start must be 'none' or a game with its own section, "
                                 "'snake' or 'pong'");
    }
    if (games.size() > 1) {
        throw std::runtime_error("With two games, games.start must say which one is on after the "
                                 "start: 'snake', 'pong', or 'none'");
    }
    return games.front().id;
}

} // namespace

Config load_config(const std::filesystem::path &filename) {
    const auto root = toml::parse_file(filename.u8string());
    reject_old_layout(root);
    check_keys(root, {"sip", "games", "snake", "pong", "audio", "osc", "queue", "call_log"}, "");
    const auto &sip = require_section(root, "sip");
    const auto &osc = require_section(root, "osc");
    check_keys(sip, {"server"}, "sip");
    check_keys(osc, {"address_family", "bind_host", "bind_port", "remote_host", "remote_port"},
               "osc");

    const auto family_name = require_string(osc, "osc", "address_family");
    AddressFamily family;
    if (family_name == "ipv4") {
        family = AddressFamily::ipv4;
    } else if (family_name == "ipv6") {
        family = AddressFamily::ipv6;
    } else if (family_name == "auto") {
        family = AddressFamily::automatic;
    } else {
        throw std::runtime_error("osc.address_family must be 'ipv4', 'ipv6', or 'auto'");
    }

    const auto base = std::filesystem::absolute(filename).parent_path();
    std::map<AudioKey, std::filesystem::path> shared_sounds;
    if (root.contains("audio")) {
        shared_sounds = read_sounds(require_section(root, "audio"), "audio", std::nullopt, base);
    }
    const bool only_game = !root.contains("snake") || !root.contains("pong");
    std::vector<GameConfig> games;
    for (const auto id : {GameId::snake, GameId::pong}) {
        if (root.contains(name_of(id))) {
            games.push_back(read_game(root, id, shared_sounds, only_game, base));
        }
    }
    if (games.empty()) {
        throw std::runtime_error("Required configuration section: snake, pong, or both");
    }
    if (games.size() > 1 && games[0].username == games[1].username) {
        throw std::runtime_error("snake.username and pong.username must be different numbers");
    }
    const auto start = read_start(root, games);

    QueueConfig queue_config;
    if (root.contains("queue")) {
        const auto &queue = require_section(root, "queue");
        check_keys(queue,
                   {"check_interval_seconds", "max_missed_checks", "goodbye_fallback_seconds"},
                   "queue");
        queue_config.check_interval_seconds = optional_integer(
            queue, "queue", "check_interval_seconds", 10, 600, queue_config.check_interval_seconds);
        queue_config.max_missed_checks = optional_integer(queue, "queue", "max_missed_checks", 1,
                                                          100, queue_config.max_missed_checks);
        queue_config.goodbye_fallback_seconds =
            optional_integer(queue, "queue", "goodbye_fallback_seconds", 1, 60,
                             queue_config.goodbye_fallback_seconds);
    }

    std::optional<CallLogConfig> call_log_config;
    if (root.contains("call_log")) {
        const auto &call_log = require_section(root, "call_log");
        check_keys(call_log, {"directory"}, "call_log");
        const auto path =
            std::filesystem::u8path(require_string(call_log, "call_log", "directory"));
        call_log_config =
            CallLogConfig{(path.is_absolute() ? path : base / path).lexically_normal()};
    }

    return {{require_string(sip, "sip", "server")},
            std::move(games),
            start,
            {family, require_string(osc, "osc", "bind_host"), require_port(osc, "bind_port"),
             require_string(osc, "osc", "remote_host"), require_port(osc, "remote_port")},
            queue_config,
            call_log_config};
}

} // namespace eventgamer
