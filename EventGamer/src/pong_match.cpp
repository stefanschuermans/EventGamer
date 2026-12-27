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

#include "pong_match.h"
#include "game_message.h"
#include "mapper_watch.h"
#include "timeout_manager.h"

#include <iostream>
#include <string>

namespace eventgamer {
namespace {

const char *name_of(PongMatch::Side side) {
    return side == PongMatch::Side::left ? "left" : "right";
}

} // namespace

PongMatch::PongMatch(GameProtocol &protocol, TimeoutManager &timeout_manager,
                     MapperWatch &mapper_watch, unsigned int no_input_timeout_seconds)
    : protocol_(protocol), timeout_manager_(timeout_manager), mapper_watch_(mapper_watch),
      no_input_timeout_seconds_(no_input_timeout_seconds),
      seats_{Seat(timeout_manager, *this, Side::left), Seat(timeout_manager, *this, Side::right)} {
    protocol_.setHandler(game_over_address(GameId::pong), [this](const OSCMessage &message) {
        log_received(message);
        mapper_watch_.replyReceived();
        gameOver();
    });
}

PongMatch::~PongMatch() {
    for (auto &seat : seats_)
        timeout_manager_.cancelTimeout(seat);
    protocol_.setHandler(game_over_address(GameId::pong), {});
}

std::vector<std::shared_ptr<Logic>> PongMatch::seats(const std::shared_ptr<PongMatch> &match) {
    return {{match, &match->seat(Side::left)}, {match, &match->seat(Side::right)}};
}

void PongMatch::playerJoined(Seat &seat) {
    std::cout << "pong player joining " << name_of(seat.side) << std::endl;
    seat.taken = true;
    if (!seats_[0].taken || !seats_[1].taken)
        return;
    std::cout << "pong match complete" << std::endl;
    state_ = State::intro;
    for (auto &player : seats_) {
        player.heard_start = false;
        player.record().becamePlayer();
        restartTimeout(player);
        // No restart: as in GameLogic, the first direction starts the match, which
        // also gives MadMapper time to finish the previous one's blinking and crown.
        if (player.lost_opponent)
            player.playAudio(AudioKey::opponent_left);
        else
            playStart(player);
        player.lost_opponent = false;
    }
}

void PongMatch::playerLeaving(Seat &seat) {
    std::cout << "pong player leaving " << name_of(seat.side) << std::endl;
    seat.taken = false;
    seat.lost_opponent = false;
    auto &other = seatOn(seat.side == Side::left ? Side::right : Side::left);
    if (state_ == State::incomplete || state_ == State::over) {
        // After game over, the other player may still hear the announcement.
        if (!other.taken)
            state_ = State::incomplete;
        return;
    }
    // Forget the match before sending, as in GameLogic.
    const bool running = state_ == State::running;
    state_ = State::incomplete;
    // The queue gives the other player a new opponent or lets them wait.
    other.lost_opponent = true;
    other.record().opponentLeft();
    other.stopBackground();
    timeout_manager_.cancelTimeout(other);
    if (running) {
        send_to_game(protocol_, {"/pong/stop", {1.0f}});
        mapper_watch_.stopSent();
    }
}

void PongMatch::keyPressed(Seat &seat, char key) {
    std::cout << "pong key " << (key <= ' ' ? '?' : key) << ' ' << name_of(seat.side) << std::endl;
    if (state_ != State::incomplete)
        restartTimeout(seat);
    if (key != '2' && key != '8') {
        seat.record().otherKeyPressed();
        return;
    }
    switch (state_) {
    case State::ready:
        // MadMapper starts a new match on the first direction of either player.
        std::cout << "pong match started by first direction" << std::endl;
        state_ = State::running;
        for (auto &player : seats_)
            player.record().gameStarted();
        break;
    case State::running:
        break;
    case State::intro:
        std::cout << "pong key ignored: announcement still playing" << std::endl;
        seat.record().directionIgnored();
        return;
    case State::over:
    case State::incomplete:
        std::cout << "pong key ignored: no running match" << std::endl;
        seat.record().directionIgnored();
        return;
    }
    const bool up = key == '2';
    seat.record().directionSent(up ? CallRecord::Direction::up : CallRecord::Direction::down);
    send_to_game(protocol_,
                 {std::string{"/pong/"} + name_of(seat.side) + (up ? "/up" : "/down"), {1.0f}});
}

void PongMatch::audioFinished(Seat &seat, AudioKey audio) {
    if (state_ == State::over && audio == AudioKey::game_over) {
        seat.hangUp();
        return;
    }
    if (state_ != State::intro)
        return;
    if (audio == AudioKey::opponent_left) {
        restartTimeout(seat);
        playStart(seat);
        return;
    }
    if (audio != AudioKey::game_starts_left && audio != AudioKey::game_starts_right)
        return;
    seat.heard_start = true;
    if (!seats_[0].heard_start || !seats_[1].heard_start)
        return;
    std::cout << "pong match ready, waiting for first direction" << std::endl;
    state_ = State::ready;
    for (auto &player : seats_) {
        player.record().gameReady();
        // Listening must not cost a player their time.
        restartTimeout(player);
        // Repeats until game over or the end of the match.
        player.playBackground(AudioKey::game_music);
    }
}

void PongMatch::timeoutExpired(Seat &seat) {
    std::cout << "pong timeout " << name_of(seat.side) << std::endl;
    seat.record().timedOut();
    seat.hangUp();
}

void PongMatch::gameOver() {
    // As in GameLogic: repeated replies and replies to a stop arrive while not running.
    if (state_ != State::running) {
        std::cout << "game over ignored: no running match" << std::endl;
        return;
    }
    std::cout << "pong match over" << std::endl;
    state_ = State::over;
    for (auto &player : seats_) {
        player.record().gameOver();
        // Counted from the last key, the timeout could cut off the announcement.
        restartTimeout(player);
        player.stopBackground();
        player.playAudio(AudioKey::game_over);
    }
}

void PongMatch::playStart(Seat &seat) {
    seat.playAudio(seat.side == Side::left ? AudioKey::game_starts_left
                                           : AudioKey::game_starts_right);
}

void PongMatch::restartTimeout(Seat &seat) {
    if (no_input_timeout_seconds_ == 0)
        return;
    timeout_manager_.registerTimeout(seat, state_ == State::intro ? start_announcement_limit_seconds
                                                                  : no_input_timeout_seconds_);
}

} // namespace eventgamer
