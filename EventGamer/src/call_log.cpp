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

#include "call_log.h"

#include <array>
#include <chrono>
#include <ctime>
#include <exception>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace eventgamer {
namespace {

std::tm local_time(CallRecord::WallClock::time_point time) {
    const auto seconds = CallRecord::WallClock::to_time_t(time);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    return local;
}

std::string format_time(const std::tm &time, const char *format) {
    std::array<char, 64> buffer;
    return {buffer.data(), std::strftime(buffer.data(), buffer.size(), format, &time)};
}

std::string three_digits(long long value) {
    const auto digits = std::to_string(value);
    return std::string(digits.size() < 3 ? 3 - digits.size() : 0, '0') + digits;
}

// ISO 8601 with milliseconds and UTC offset: 2026-12-27T21:14:03.120+01:00
std::string timestamp(CallRecord::WallClock::time_point time) {
    using namespace std::chrono;
    // Round down, so the milliseconds belong to the second printed before them.
    const auto whole_seconds = floor<seconds>(time);
    const auto local = local_time(whole_seconds);
    auto offset = format_time(local, "%z"); // +0100
    if (offset.size() == 5)
        offset.insert(3, ":");
    return format_time(local, "%Y-%m-%dT%H:%M:%S") + '.' +
           three_digits(duration_cast<milliseconds>(time - whole_seconds).count()) + offset;
}

// Length of the valid UTF-8 sequence at the start of text, 0 if it is invalid.
std::size_t utf8_length(std::string_view text) {
    const auto byte = [&](std::size_t index) { return static_cast<unsigned char>(text[index]); };
    const unsigned char first = byte(0);
    if (first < 0x80)
        return 1;
    std::size_t length;
    // The second byte has a smaller range after some first bytes: this excludes
    // overlong encodings, surrogates, and values above U+10FFFF.
    unsigned char lowest = 0x80;
    unsigned char highest = 0xBF;
    if (first >= 0xC2 && first <= 0xDF) {
        length = 2;
    } else if (first >= 0xE0 && first <= 0xEF) {
        length = 3;
        if (first == 0xE0)
            lowest = 0xA0;
        if (first == 0xED)
            highest = 0x9F;
    } else if (first >= 0xF0 && first <= 0xF4) {
        length = 4;
        if (first == 0xF0)
            lowest = 0x90;
        if (first == 0xF4)
            highest = 0x8F;
    } else {
        return 0;
    }
    if (text.size() < length || byte(1) < lowest || byte(1) > highest)
        return 0;
    for (std::size_t index = 2; index < length; ++index) {
        if (byte(index) < 0x80 || byte(index) > 0xBF)
            return 0;
    }
    return length;
}

// Caller names come from other people's phones and may contain anything.
std::string json_string(std::string_view text) {
    static constexpr char hex[] = "0123456789abcdef";
    std::string result = "\"";
    while (!text.empty()) {
        const std::size_t length = utf8_length(text);
        const auto first = static_cast<unsigned char>(text.front());
        if (length == 0) {
            result += "\\ufffd"; // replacement character
            text.remove_prefix(1);
            continue;
        }
        if (first == '"' || first == '\\') {
            result += '\\';
            result += text.front();
        } else if (first < 0x20 || first == 0x7F) {
            result += "\\u00";
            result += hex[first >> 4];
            result += hex[first & 0xF];
        } else {
            result += text.substr(0, length);
        }
        text.remove_prefix(length);
    }
    return result + '"';
}

// Builds one JSON object; values are already encoded as JSON.
class JsonObject {
  public:
    void add(std::string_view key, const std::string &value) {
        text_ += text_.empty() ? "{" : ", ";
        text_ += json_string(key) + ": " + value;
    }
    void add(std::string_view key, unsigned int value) { add(key, std::to_string(value)); }
    // Seconds with millisecond precision; left out if the time is unknown.
    void add(std::string_view key, const std::optional<CallRecord::Clock::duration> &duration) {
        if (!duration)
            return;
        const long long milliseconds =
            std::chrono::duration_cast<std::chrono::milliseconds>(*duration).count();
        add(key, std::to_string(milliseconds / 1000) + '.' + three_digits(milliseconds % 1000));
    }
    std::string str() const { return text_.empty() ? "{}" : text_ + '}'; }

  private:
    std::string text_;
};

const char *name_of(CallRecord::Result result) {
    switch (result) {
    case CallRecord::Result::game_over:
        return "game_over";
    case CallRecord::Result::left_game:
        return "left_game";
    case CallRecord::Result::game_timeout:
        return "game_timeout";
    case CallRecord::Result::never_started:
        return "never_started";
    case CallRecord::Result::start_timeout:
        return "start_timeout";
    case CallRecord::Result::left_queue:
        return "left_queue";
    case CallRecord::Result::queue_timeout:
        return "queue_timeout";
    case CallRecord::Result::busy:
        return "busy";
    case CallRecord::Result::shutdown:
        return "shutdown";
    case CallRecord::Result::error:
        return "error";
    }
    return "unknown";
}

// Creates the directory and appends text to the file, throwing on any failure.
void append(const std::filesystem::path &file, const std::string &text) {
    const auto failed = [&](const std::string &reason) {
        return std::runtime_error("Cannot write call log " + file.u8string() + ": " + reason);
    };
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (error)
        throw failed(error.message());
    std::ofstream stream(file, std::ios::binary | std::ios::app);
    if (!stream.is_open())
        throw failed("cannot open the file");
    stream << text;
    stream.close();
    if (!stream)
        throw failed("writing failed");
}

} // namespace

std::string to_json(const CallRecord &record) {
    JsonObject call;
    call.add("start", json_string(timestamp(record.start())));
    call.add("caller", json_string(record.caller().number));
    call.add("name", json_string(record.caller().name));
    call.add("result", json_string(name_of(record.result())));
    call.add("call_s", record.callDuration());
    if (const auto &queue = record.queue()) {
        JsonObject object;
        object.add("position", queue->position);
        object.add("wait_s", record.waitDuration());
        object.add("keys", queue->keys);
        object.add("prompts", queue->prompts);
        call.add("queue", object.str());
    }
    if (const auto &game = record.game()) {
        JsonObject object;
        object.add("first_key_s", record.firstKeyDelay());
        object.add("play_s", record.playDuration());
        object.add("up", game->up);
        object.add("down", game->down);
        object.add("left", game->left);
        object.add("right", game->right);
        object.add("other", game->other);
        object.add("ignored", game->ignored);
        call.add("game", object.str());
    }
    return call.str();
}

CallLog::CallLog(std::filesystem::path directory) : directory_(std::move(directory)) {
    append(file(CallRecord::WallClock::now()), "");
}

void CallLog::write(const CallRecord &record) noexcept {
    try {
        append(file(record.start()), to_json(record) + '\n');
    } catch (const std::exception &error) {
        std::cerr << "Warning: " << error.what() << std::endl;
    }
}

std::filesystem::path CallLog::file(CallRecord::WallClock::time_point start) const {
    return directory_ / ("calls-" + format_time(local_time(start), "%Y-%m-%d") + ".jsonl");
}

} // namespace eventgamer
