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

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace eventgamer;
namespace fs = std::filesystem;

namespace {

void require(bool condition, const std::string &message) {
    if (!condition)
        throw std::runtime_error(message);
}

// A directory with two password files, removed at the end of the test.
struct Fixture {
    fs::path directory =
        fs::temp_directory_path() /
        ("eventgamer_config_test_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    Fixture() {
        fs::create_directories(directory);
        write("snake.txt", "snake-test\n");
        write("pong.txt", "pong-test\n");
    }
    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(directory, ignored);
    }
    Fixture(const Fixture &) = delete;
    Fixture &operator=(const Fixture &) = delete;

    void write(const std::string &name, const std::string &text) const {
        std::ofstream(directory / name, std::ios::binary) << text;
    }
    Config load(const std::string &text) const {
        write("test.toml", text);
        return load_config(directory / "test.toml");
    }
    // The error must name everything the user needs to fix the file.
    void rejects(const std::string &text, const std::vector<std::string> &parts) const {
        try {
            load(text);
        } catch (const std::exception &error) {
            const std::string message = error.what();
            for (const auto &part : parts)
                require(message.find(part) != std::string::npos,
                        "Error does not mention \"" + part + "\": " + message);
            return;
        }
        throw std::runtime_error("Accepted a configuration that lacks or breaks: " + parts.front());
    }
};

const std::string base = R"([sip]
server = "sip.example.test"
[osc]
address_family = "ipv4"
bind_host = "127.0.0.1"
bind_port = 9001
remote_host = "127.0.0.1"
remote_port = 8011
)";

// Everything that both games need, except unavailable.
const std::string shared = R"([audio]
queue_position = "shared/position.wav"
digit_0 = "shared/0.wav"
digit_1 = "shared/1.wav"
digit_2 = "shared/2.wav"
digit_3 = "shared/3.wav"
digit_4 = "shared/4.wav"
digit_5 = "shared/5.wav"
digit_6 = "shared/6.wav"
digit_7 = "shared/7.wav"
digit_8 = "shared/8.wav"
digit_9 = "shared/9.wav"
number_10 = "shared/10.wav"
number_11 = "shared/11.wav"
number_12 = "shared/12.wav"
number_13 = "shared/13.wav"
number_14 = "shared/14.wav"
number_15 = "shared/15.wav"
number_16 = "shared/16.wav"
number_17 = "shared/17.wav"
number_18 = "shared/18.wav"
number_19 = "shared/19.wav"
number_20 = "shared/20.wav"
queue_press_key = "shared/press_key.wav"
game_over = "shared/game_over.wav"
no_game = "shared/no_game.wav"
)";

const std::string snake = R"([snake]
username = "1001"
password_file = "snake.txt"
no_input_timeout_seconds = 15
[snake.audio]
game_starts = "snake/starts.wav"
)";

const std::string pong = R"([pong]
username = "1002"
password_file = "pong.txt"
[pong.audio]
game_starts_left = "pong/left.wav"
game_starts_right = "pong/right.wav"
waiting_for_opponent = "pong/waiting.wav"
)";

const std::string snake_unavailable = "unavailable = \"snake/unavailable.wav\"\n";
const std::string pong_unavailable = "unavailable = \"pong/unavailable.wav\"\n";
const std::string start_pong = "[games]\nstart = \"pong\"\n";
const std::string both = base + shared + snake + snake_unavailable + pong + pong_unavailable;

void checkBothGames(const Fixture &f) {
    const auto config = f.load(both + "game_over = \"pong/over.wav\"\n" + start_pong);
    require(config.sip.server == "sip.example.test", "Wrong server");
    require(config.games.size() == 2, "Wrong number of games");
    const auto &first = config.games[0];
    const auto &second = config.games[1];
    require(first.id == GameId::snake && first.username == "1001" &&
                first.password == "snake-test" && first.no_input_timeout_seconds == 15,
            "Snake read wrongly");
    require(second.id == GameId::pong && second.username == "1002" &&
                second.password == "pong-test" && second.no_input_timeout_seconds == 20,
            "Pong read wrongly");
    require(config.start == GameId::pong, "Wrong game after the start");

    const auto is = [&f](const GameConfig &game, AudioKey key, const char *path) {
        const auto sound = game.audio.paths.find(key);
        return sound != game.audio.paths.end() &&
               sound->second == (fs::absolute(f.directory) / path).lexically_normal();
    };
    require(is(first, AudioKey::game_over, "shared/game_over.wav") &&
                is(second, AudioKey::game_over, "pong/over.wav"),
            "A game's own sound must come before the shared one");
    require(is(first, AudioKey::unavailable, "snake/unavailable.wav") &&
                is(second, AudioKey::unavailable, "pong/unavailable.wav"),
            "Each number needs its own announcement");
    require(is(first, AudioKey::digit_7, "shared/7.wav") &&
                is(second, AudioKey::digit_7, "shared/7.wav"),
            "Shared sound missing");
    require(is(first, AudioKey::number_10, "shared/10.wav") &&
                is(first, AudioKey::number_20, "shared/20.wav"),
            "Number read wrongly");
    require(first.audio.paths.count(AudioKey::game_starts_left) == 0 &&
                second.audio.paths.count(AudioKey::game_starts) == 0,
            "Sound of the other game loaded");
    require(first.audio.paths.count(AudioKey::queue_music) == 0, "Optional sound invented");

    require(!f.load(both + "[games]\nstart = \"none\"\n").start, "none must start no game");
}

void checkOneGame(const Fixture &f) {
    // Nobody can be sent to another game, so unavailable is not needed.
    const auto only_snake = f.load(base + shared + snake);
    require(only_snake.games.size() == 1 && only_snake.start == GameId::snake,
            "Only game must be on after the start");
    const auto only_pong = f.load(base + shared + pong);
    require(only_pong.games.size() == 1 && only_pong.start == GameId::pong,
            "Pong must work without Snake");
    // A shared section may serve configs of either game.
    f.load(base + shared + "game_starts_left = \"unused.wav\"\n" + snake);
    f.rejects(base + shared + snake + start_pong, {"games.start"});
}

void checkErrors(const Fixture &f) {
    f.rejects(base + shared, {"snake, pong"});
    f.rejects(both, {"games.start", "'none'"});
    f.rejects(both + "[games]\nstart = \"tetris\"\n", {"games.start"});
    f.rejects(base + shared + snake + pong + pong_unavailable + start_pong,
              {"snake.audio.unavailable", "audio.unavailable"});
    f.rejects(base + snake, {"snake.audio."});
    // Configs from before the numbers had their own sounds.
    auto no_number = base + shared + snake;
    no_number.replace(no_number.find("number_13 = "), 9, "# missing");
    f.rejects(no_number, {"snake.audio.number_13", "audio.number_13"});
    f.rejects(base + shared + snake + "game_starts_left = \"left.wav\"\n",
              {"snake.audio.game_starts_left", "pong"});
    f.rejects(base + shared + snake + "typo = \"typo.wav\"\n", {"snake.audio.typo"});
    f.rejects(base + shared + snake + "in_queue = \"old.wav\"\n",
              {"snake.audio.in_queue", "snake.audio.queue_position"});
    f.rejects(base + shared + "[snake]\nusername = \"1001\"\npassword_file = \"missing.txt\"\n",
              {"snake.password_file"});

    auto same_number = both + start_pong;
    same_number.replace(same_number.find("1002"), 4, "1001");
    f.rejects(same_number, {"snake.username", "pong.username"});
}

void checkOldLayout(const Fixture &f) {
    const std::string advice = "[snake]";
    auto old = base + shared;
    old.replace(old.find("[osc]"), 5, "username = \"1001\"\npassword_file = \"snake.txt\"\n[osc]");
    f.rejects(old, {"old layout", advice, "sip.username"});
    f.rejects(base + shared + snake + "[game]\nno_input_timeout_seconds = 20\n",
              {"old layout", advice, "game.no_input_timeout_seconds"});
}

} // namespace

int main() {
    try {
        const Fixture fixture;
        checkBothGames(fixture);
        checkOneGame(fixture);
        checkErrors(fixture);
        checkOldLayout(fixture);
        std::cout << "Config checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
