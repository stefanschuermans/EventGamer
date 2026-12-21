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

#include "call_record.h"
#include "game_logic.h"
#include "game_protocol.h"
#include "mapper_watch.h"
#include "timeout_manager.h"

#include <asio.hpp>
#include <osc/OscOutboundPacketStream.h>
#include <osc/OscReceivedElements.h>

#include <array>
#include <chrono>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace eventgamer;

namespace {

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

// Stands in for ActiveCall: hanging up detaches the logic, like setLogic(nullptr).
class FakeClient final : public Client {
  public:
    void playAudio(AudioKey audio) override {
        played.push_back(audio);
        stops_before_last_play = background_stops;
    }
    void playBackground(AudioKey audio) override { looped.push_back(audio); }
    void stopBackground() override { ++background_stops; }
    void hangUp() override {
        ++hangups;
        call.ended();
        if (auto *current = logic) {
            logic = nullptr;
            current->clientDetach();
        }
    }

    CallRecord &record() override { return call; }

    Logic *logic = nullptr;
    CallRecord call;
    std::vector<AudioKey> played;
    std::vector<AudioKey> looped;
    unsigned int background_stops = 0;
    unsigned int stops_before_last_play = 0;
    unsigned int hangups = 0;
};

// Plays the MadMapper side of the OSC connection on a loopback socket.
class FakeMapper {
  public:
    FakeMapper() : socket_(context_) {
        socket_.open(asio::ip::udp::v4());
        socket_.bind({asio::ip::make_address("127.0.0.1"), 0});
        socket_.non_blocking(true);
    }

    std::uint16_t port() const { return socket_.local_endpoint().port(); }

    // Next received OSC address, or nothing if no datagram arrives in time.
    std::optional<std::string> receive(std::chrono::milliseconds timeout) {
        const auto end = std::chrono::steady_clock::now() + timeout;
        do {
            asio::error_code error;
            const auto size = socket_.receive_from(asio::buffer(buffer_), eventgamer_, 0, error);
            if (!error) {
                osc::ReceivedPacket packet(buffer_.data(),
                                           static_cast<osc::osc_bundle_element_size_t>(size));
                return std::string(osc::ReceivedMessage(packet).AddressPattern());
            }
            require(error == asio::error::would_block || error == asio::error::try_again,
                    "UDP receive failed");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < end);
        return std::nullopt;
    }

    void expect(const std::string &address) {
        const auto received = receive(std::chrono::seconds(2));
        require(received.has_value(), "Expected OSC message was not sent");
        if (*received != address) {
            throw std::runtime_error("Expected " + address + " but received " + *received);
        }
    }

    void expectNothing() {
        const auto received = receive(std::chrono::milliseconds(50));
        if (received) {
            throw std::runtime_error("Unexpected OSC message " + *received);
        }
    }

    // Requires a message from EventGamer first, so its address is known.
    void sendGameOver(GameProtocol &protocol) {
        std::array<char, 256> data;
        osc::OutboundPacketStream packet(data.data(), data.size());
        packet << osc::BeginMessage("/snake_reply/game_over") << 1.0f << osc::EndMessage;
        socket_.send_to(asio::buffer(packet.Data(), packet.Size()), eventgamer_);
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (std::chrono::steady_clock::now() < end) {
            protocol.poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

  private:
    asio::io_context context_;
    asio::ip::udp::socket socket_;
    asio::ip::udp::endpoint eventgamer_;
    std::array<char, 65536> buffer_;
};

// Whether the timeout of a logic expires this many seconds after a moment just
// before it was started.
bool expiresAfter(const TimeoutManager &timeouts, const Logic &logic,
                  TimeoutManager::TimePoint before, unsigned int seconds) {
    const auto deadline = timeouts.deadline(logic);
    const auto expected = before + std::chrono::seconds(seconds);
    return deadline && *deadline >= expected && *deadline < expected + std::chrono::seconds(1);
}

void attach(GameLogic &game, FakeClient &client) {
    client.logic = &game;
    game.clientAttach(client);
}

void detach(FakeClient &client) {
    if (auto *current = client.logic) {
        client.logic = nullptr;
        current->clientDetach();
    }
}

} // namespace

int main() {
    try {
        FakeMapper mapper;
        OSCTransport transport({AddressFamily::ipv4, "127.0.0.1", 0, "127.0.0.1", mapper.port()});
        GameProtocol protocol(transport);
        TimeoutManager timeout_manager;
        MapperWatch mapper_watch;
        GameLogic game(protocol, timeout_manager, mapper_watch, GameConfig{});
        // Let the fake mapper learn EventGamer's address for its replies.
        protocol.sendMessage({"/test/probe", {}});
        mapper.expect("/test/probe");

        {
            // No restart on attach; directions wait for the announcement.
            FakeClient player;
            attach(game, player);
            mapper.expectNothing();
            require(player.played == std::vector<AudioKey>{AudioKey::game_starts},
                    "Game start announcement not played");
            game.keyPressed('2');
            mapper.expectNothing();
            require(player.looped.empty(), "Music started during the announcement");

            game.audioFinished(AudioKey::game_starts);
            require(player.looped == std::vector<AudioKey>{AudioKey::game_music},
                    "Music not started after the announcement");
            game.keyPressed('5');
            mapper.expectNothing();
            game.keyPressed('2');
            mapper.expect("/snake/up");
            game.keyPressed('4');
            mapper.expect("/snake/left");

            // Leaving a running game (e.g. remote hang-up) stops it.
            detach(player);
            mapper.expect("/snake/stop");
            require(player.hangups == 0, "Detaching must not hang up");
            // The unanswered stop is noticed, and so is the next reply.
            const auto later = MapperWatch::Clock::now() + MapperWatch::reply_timeout;
            require(mapper_watch.poll(later) == MapperWatch::Change::silent,
                    "Missing reply to the stop not noticed");
            mapper.sendGameOver(protocol);
            require(mapper_watch.poll(later) == MapperWatch::Change::responding,
                    "Reply without a running game not noticed");

            require(player.call.result() == CallRecord::Result::left_game,
                    "Leaving a running game recorded with the wrong result");
            const auto &keys = player.call.game();
            require(keys && keys->up == 1 && keys->left == 1 && keys->down == 0 &&
                        keys->right == 0 && keys->ignored == 1 && keys->other == 1,
                    "Key presses recorded wrongly");
            require(player.call.firstKeyDelay().has_value(), "First direction not recorded");
        }

        {
            // A player who never started a game leaves without a stop.
            FakeClient player;
            attach(game, player);
            game.audioFinished(AudioKey::game_starts);
            detach(player);
            mapper.expectNothing();
        }

        {
            // Game over is accepted once; duplicates are ignored.
            FakeClient player;
            attach(game, player);
            game.audioFinished(AudioKey::game_starts);
            game.keyPressed('8');
            mapper.expect("/snake/down");
            mapper.sendGameOver(protocol);
            mapper.sendGameOver(protocol);
            mapper.sendGameOver(protocol);
            require(player.played ==
                        std::vector<AudioKey>{AudioKey::game_starts, AudioKey::game_over},
                    "Game over announcement must play exactly once");
            require(player.looped == std::vector<AudioKey>{AudioKey::game_music},
                    "Music must not restart after game over");
            require(player.background_stops == 1 && player.stops_before_last_play == 1,
                    "Music not stopped before the game over announcement");
            game.keyPressed('6');
            mapper.expectNothing();
            require(player.hangups == 0, "Hung up before the announcement finished");
            game.audioFinished(AudioKey::game_over);
            require(player.hangups == 1, "Not hung up after game over announcement");
            require(player.call.result() == CallRecord::Result::game_over,
                    "Finished game recorded with the wrong result");
            require(player.call.playDuration().has_value(), "Playing time not recorded");
            require(player.call.game()->down == 1 && player.call.game()->ignored == 1,
                    "Key after game over not recorded as ignored");
            // The game already ended on the MadMapper side: no stop.
            mapper.expectNothing();
        }

        {
            // A stale game over from the previous player's stop is ignored.
            FakeClient previous;
            attach(game, previous);
            game.audioFinished(AudioKey::game_starts);
            game.keyPressed('6');
            mapper.expect("/snake/right");
            detach(previous);
            mapper.expect("/snake/stop");

            FakeClient next;
            attach(game, next);
            mapper.sendGameOver(protocol);
            require(next.looped.empty(), "Stale game over started the music");
            game.audioFinished(AudioKey::game_starts);
            mapper.sendGameOver(protocol);
            require(next.played == std::vector<AudioKey>{AudioKey::game_starts},
                    "Stale game over reached the next player");
            require(next.hangups == 0, "Stale game over hung up the next player");
            game.keyPressed('2');
            mapper.expect("/snake/up");
            detach(next);
            mapper.expect("/snake/stop");
        }

        {
            // The no-input timeout comes from the config and restarts with every key.
            // This logic takes over the OSC replies from the one above.
            GameLogic timed(protocol, timeout_manager, mapper_watch, GameConfig{37});
            FakeClient player;
            auto before = std::chrono::steady_clock::now();
            attach(timed, player);
            require(expiresAfter(timeout_manager, timed, before, 37),
                    "Configured timeout not started for a new player");
            timed.audioFinished(AudioKey::game_starts);
            before = std::chrono::steady_clock::now();
            timed.keyPressed('2');
            mapper.expect("/snake/up");
            require(expiresAfter(timeout_manager, timed, before, 37),
                    "Configured timeout not restarted by a key");
            timed.timeoutExpired();
            mapper.expect("/snake/stop");
            require(player.hangups == 1 && player.call.result() == CallRecord::Result::game_timeout,
                    "Timeout must hang up the player");
            require(!timeout_manager.deadline(timed), "Timeout left running after the player");
        }

        {
            // 0 turns the timeout off; the game works as usual.
            GameLogic untimed(protocol, timeout_manager, mapper_watch, GameConfig{0});
            FakeClient player;
            attach(untimed, player);
            require(!timeout_manager.deadline(untimed), "Timeout started although it is off");
            untimed.audioFinished(AudioKey::game_starts);
            untimed.keyPressed('4');
            mapper.expect("/snake/left");
            untimed.keyPressed('5');
            require(!timeout_manager.deadline(untimed),
                    "Key started the timeout although it is off");
            detach(player);
            mapper.expect("/snake/stop");
            require(player.hangups == 0, "Player hung up although the timeout is off");
        }

        std::cout << "Game logic checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
