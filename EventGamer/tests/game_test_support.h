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

// Stand-ins for the phone call and for MadMapper, shared by the tests of the games.

#pragma once

#include "call_queue.h"
#include "call_record.h"
#include "client.h"
#include "game_id.h"
#include "game_protocol.h"
#include "logic.h"
#include "timeout_manager.h"

#include <asio.hpp>
#include <osc/OscOutboundPacketStream.h>
#include <osc/OscReceivedElements.h>

#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace eventgamer {

inline void require(bool condition, const char *message) {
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

// Stands in for ActiveCall in the queue.
class FakeCall final : public QueueMember {
  public:
    void playAudio(AudioKey audio) override { playing = audio; }
    void playBackground(AudioKey) override {}
    void stopBackground() override {}
    void hangUp() override {
        ended = true;
        call.ended();
        setLogic(nullptr);
    }
    CallRecord &record() override { return call; }
    bool inQueue() const override { return !ended; }
    bool onHold() const override { return false; }
    const std::shared_ptr<Logic> &logic() const override { return logic_; }
    void setLogic(std::shared_ptr<Logic> next) override {
        if (auto previous = logic_)
            previous->clientDetach();
        playing.reset();
        logic_ = std::move(next);
        if (auto current = logic_)
            current->clientAttach(*this);
    }

    // The queue notices on its next update.
    void remoteHangUp() { ended = true; }
    void press(char key) {
        if (auto current = logic_)
            current->keyPressed(key);
    }
    // The current announcement ends; the logic may start the next one.
    void finishAudio() {
        const auto finished = std::exchange(playing, std::nullopt);
        require(finished.has_value(), "No announcement playing");
        logic_->audioFinished(*finished);
    }
    void timeout() { logic_->timeoutExpired(); }

    CallRecord call;
    std::optional<AudioKey> playing;
    bool ended = false;

  private:
    std::shared_ptr<Logic> logic_;
};

// A caller who waits, or whose game is not on. Its keys must not reach a game.
class SilentLogic final : public Logic {
  public:
    using Logic::Logic;
    void keyPressed(char) override {}
    void clientAttached() override {}
    void clientDetaching() override {}
    void audioFinished(AudioKey) override {}
    void setQueuePosition(unsigned int) override {}
    void timeoutExpired() override {}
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

    // Next received OSC address, or nothing if no datagram arrives in time. Every
    // message to a game must carry exactly one float 1.0.
    std::optional<std::string> receive(std::chrono::milliseconds timeout) {
        const auto end = std::chrono::steady_clock::now() + timeout;
        do {
            asio::error_code error;
            const auto size = socket_.receive_from(asio::buffer(buffer_), eventgamer_, 0, error);
            if (!error) {
                osc::ReceivedPacket packet(buffer_.data(),
                                           static_cast<osc::osc_bundle_element_size_t>(size));
                const osc::ReceivedMessage message(packet);
                const std::string address(message.AddressPattern());
                if (address.rfind("/snake/", 0) == 0 || address.rfind("/pong/", 0) == 0) {
                    const auto argument = message.ArgumentsBegin();
                    require(message.ArgumentCount() == 1 && argument->IsFloat() &&
                                argument->AsFloat() == 1.0f,
                            "Game message without exactly one float 1.0");
                }
                return address;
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
    void sendGameOver(GameProtocol &protocol, GameId game = GameId::snake) {
        std::array<char, 256> data;
        osc::OutboundPacketStream packet(data.data(), data.size());
        packet << osc::BeginMessage(game_over_address(game)) << 1.0f << osc::EndMessage;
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
inline bool expiresAfter(const TimeoutManager &timeouts, const Logic &logic,
                         TimeoutManager::TimePoint before, unsigned int seconds) {
    const auto deadline = timeouts.deadline(logic);
    const auto expected = before + std::chrono::seconds(seconds);
    return deadline && *deadline >= expected && *deadline < expected + std::chrono::seconds(1);
}

inline void attach(Logic &logic, FakeClient &client) {
    client.logic = &logic;
    logic.clientAttach(client);
}

inline void detach(FakeClient &client) {
    if (auto *current = client.logic) {
        client.logic = nullptr;
        current->clientDetach();
    }
}

} // namespace eventgamer
