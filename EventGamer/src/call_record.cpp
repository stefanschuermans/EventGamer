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

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <utility>

namespace eventgamer {
namespace {

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

int hex_digit(char character) {
    if (character >= '0' && character <= '9')
        return character - '0';
    if (character >= 'a' && character <= 'f')
        return character - 'a' + 10;
    if (character >= 'A' && character <= 'F')
        return character - 'A' + 10;
    return -1;
}

std::string percent_decoded(std::string_view text) {
    std::string decoded;
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] == '%' && index + 2 < text.size()) {
            const int high = hex_digit(text[index + 1]);
            const int low = hex_digit(text[index + 2]);
            if (high >= 0 && low >= 0) {
                decoded += static_cast<char>(high * 16 + low);
                index += 2;
                continue;
            }
        }
        decoded += text[index];
    }
    return decoded;
}

// Reads the quoted string at the start of text and removes it from text.
std::string take_quoted(std::string_view &text) {
    std::string content;
    std::size_t index = 1;
    for (; index < text.size() && text[index] != '"'; ++index) {
        if (text[index] == '\\' && index + 1 < text.size())
            ++index;
        content += text[index];
    }
    text.remove_prefix(std::min(index + 1, text.size()));
    return content;
}

} // namespace

Caller parse_caller(std::string_view address) {
    Caller caller;
    address = trim(address);
    if (!address.empty() && address.front() == '"')
        caller.name = take_quoted(address);
    if (const auto open = address.find('<'); open != std::string_view::npos) {
        if (caller.name.empty())
            caller.name = std::string{trim(address.substr(0, open))};
        address.remove_prefix(open + 1);
        address = address.substr(0, address.find('>'));
    }
    // Remove the scheme. Without one, the first colon belongs to a port.
    for (const std::string_view scheme : {"sip:", "sips:", "tel:"}) {
        if (address.size() >= scheme.size() &&
            std::equal(scheme.begin(), scheme.end(), address.begin(),
                       [](unsigned char expected, unsigned char actual) {
                           return expected == std::tolower(actual);
                       })) {
            address.remove_prefix(scheme.size());
            break;
        }
    }
    if (const auto at = address.find('@'); at != std::string_view::npos) {
        address = address.substr(0, at);
        address = address.substr(0, address.find(':')); // optional password
    }
    caller.number = percent_decoded(trim(address.substr(0, address.find(';'))));
    return caller;
}

CallRecord::CallRecord(Caller caller, WallClock::time_point start, Clock::time_point now)
    : caller_(std::move(caller)), start_(start), arrived_(now) {}

void CallRecord::queued(unsigned int position) { queue_ = Queue{position, 0, 0}; }

void CallRecord::queueKeyPressed() {
    if (queue_ && !ended_)
        ++queue_->keys;
}

void CallRecord::queuePromptPlayed() {
    if (queue_ && !ended_)
        ++queue_->prompts;
}

void CallRecord::becamePlayer(Clock::time_point now) {
    if (ended_ || game_)
        return;
    became_player_ = now;
    game_.emplace();
}

void CallRecord::gameReady(Clock::time_point now) {
    if (!ended_)
        ready_ = now;
}

void CallRecord::gameStarted(Clock::time_point now) {
    if (ended_)
        return;
    started_ = now;
    if (!first_key_delay_)
        first_key_delay_ = between(ready_, started_);
}

void CallRecord::gameOver(Clock::time_point now) {
    if (!ended_)
        over_ = now;
}

void CallRecord::opponentLeft(Clock::time_point now) {
    // If the call is already ending for another reason, the opponent did not cause it.
    if (!game_ || ended_ || cause_ != Cause::caller)
        return;
    ++game_->opponents_left;
    stopPlaying(now);
}

void CallRecord::stopPlaying(Clock::time_point now) {
    if (started_ && !over_) {
        earlier_play_ = earlier_play_.value_or(Clock::duration::zero()) + (now - *started_);
        started_.reset();
    }
    ready_.reset();
}

void CallRecord::directionSent(Direction direction) {
    if (!game_ || ended_)
        return;
    switch (direction) {
    case Direction::up:
        ++game_->up;
        break;
    case Direction::down:
        ++game_->down;
        break;
    case Direction::left:
        ++game_->left;
        break;
    case Direction::right:
        ++game_->right;
        break;
    }
}

void CallRecord::directionIgnored() {
    if (game_ && !ended_)
        ++game_->ignored;
}

void CallRecord::otherKeyPressed() {
    if (game_ && !ended_)
        ++game_->other;
}

void CallRecord::timedOut() { setCause(Cause::timeout); }

void CallRecord::turnedAway() { setCause(Cause::busy); }

void CallRecord::shutDown() { setCause(Cause::shutdown); }

void CallRecord::failed() { setCause(Cause::error); }

void CallRecord::onHold() { setCause(Cause::hold); }

void CallRecord::gameUnavailable(Clock::time_point now) {
    if (ended_)
        return;
    setCause(Cause::unavailable);
    stopPlaying(now);
}

void CallRecord::setCause(Cause cause) {
    if (!ended_ && cause_ == Cause::caller)
        cause_ = cause;
}

void CallRecord::ended(Clock::time_point now) {
    if (!ended_)
        ended_ = now;
}

CallRecord::Result CallRecord::result() const {
    // A finished game stays one, however the call ends during its announcement.
    if (over_)
        return Result::game_over;
    switch (cause_) {
    case Cause::busy:
        return Result::busy;
    case Cause::shutdown:
        return Result::shutdown;
    case Cause::error:
        return Result::error;
    case Cause::hold:
        return Result::on_hold;
    case Cause::unavailable:
        return Result::unavailable;
    case Cause::caller:
    case Cause::timeout:
        break;
    }
    const bool timeout = cause_ == Cause::timeout;
    if (started_)
        return timeout ? Result::game_timeout : Result::left_game;
    if (game_ && game_->opponents_left > 0)
        return Result::opponent_left;
    if (became_player_)
        return timeout ? Result::start_timeout : Result::never_started;
    return timeout ? Result::queue_timeout : Result::left_queue;
}

std::optional<CallRecord::Clock::duration> CallRecord::between(const Moment &from,
                                                               const Moment &to) {
    if (!from || !to)
        return std::nullopt;
    return *to - *from;
}

std::optional<CallRecord::Clock::duration> CallRecord::callDuration() const {
    return between(arrived_, ended_);
}

std::optional<CallRecord::Clock::duration> CallRecord::waitDuration() const {
    if (!queue_)
        return std::nullopt;
    return between(arrived_, became_player_ ? became_player_ : ended_);
}

std::optional<CallRecord::Clock::duration> CallRecord::playDuration() const {
    const auto current = between(started_, over_ ? over_ : ended_);
    if (!earlier_play_)
        return current;
    return *earlier_play_ + current.value_or(Clock::duration::zero());
}

} // namespace eventgamer
