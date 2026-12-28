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

#include "call_queue.h"
#include "game_test_support.h"
#include "mapper_watch.h"
#include "pong_match.h"

#include <iostream>
#include <memory>
#include <optional>

using namespace eventgamer;

namespace {

using Side = PongMatch::Side;
using Sounds = std::vector<AudioKey>;
const auto starts_left = AudioKey::game_starts_left;
const auto starts_right = AudioKey::game_starts_right;
const auto opponent_left = AudioKey::opponent_left;
const auto game_over = AudioKey::game_over;

struct Fixture {
    explicit Fixture(unsigned int no_input_timeout_seconds = 37)
        : match(protocol, timeouts, watch, no_input_timeout_seconds) {
        // Let the fake mapper learn EventGamer's address for its replies.
        protocol.sendMessage({"/test/probe", {}});
        mapper.expect("/test/probe");
    }

    Logic &left() { return match.seat(Side::left); }
    Logic &right() { return match.seat(Side::right); }

    // Both players have heard how to play.
    void begin(FakeClient &a, FakeClient &b) {
        attach(left(), a);
        attach(right(), b);
        mapper.expect("/pong/ready");
        left().audioFinished(starts_left);
        right().audioFinished(starts_right);
    }
    void start(FakeClient &a, FakeClient &b) {
        begin(a, b);
        left().keyPressed('2');
        mapper.expect("/pong/left/up");
    }
    // No next caller takes the free seat.
    void expectStop() {
        mapper.expectNothing();
        match.settle();
        mapper.expect("/pong/stop");
        match.settle();
        mapper.expectNothing();
    }

    FakeMapper mapper;
    OSCTransport transport{{AddressFamily::ipv4, "127.0.0.1", 0, "127.0.0.1", mapper.port()}};
    GameProtocol protocol{transport};
    TimeoutManager timeouts;
    MapperWatch watch;
    PongMatch match;
};

void checkMatch() {
    Fixture f;
    FakeClient a, b;
    attach(f.left(), a);
    require(a.played.empty() && !a.call.game(), "A match must not begin with one player");
    f.left().keyPressed('2');
    f.mapper.expectNothing();
    attach(f.right(), b);
    require(a.played == Sounds{starts_left} && b.played == Sounds{starts_right},
            "Each player must hear their own side");
    f.mapper.expect("/pong/ready"); // before the announcements have finished

    // Directions count once both have heard their announcement.
    f.left().audioFinished(starts_left);
    f.left().keyPressed('2');
    f.right().keyPressed('8');
    f.mapper.expectNothing();
    require(a.looped.empty(), "Music started while the opponent was still listening");
    f.right().audioFinished(starts_right);
    require(a.looped == Sounds{AudioKey::game_music} && b.looped == Sounds{AudioKey::game_music},
            "Music not started for both");
    f.right().keyPressed('4'); // Pong has no left and right
    f.mapper.expectNothing();
    f.right().keyPressed('8');
    f.mapper.expect("/pong/right/down");
    f.right().keyPressed('2');
    f.mapper.expect("/pong/right/up");
    f.left().keyPressed('2');
    f.mapper.expect("/pong/left/up");
    f.left().keyPressed('8');
    f.mapper.expect("/pong/left/down");
    require(a.call.game()->up == 1 && a.call.game()->down == 1 && b.call.game()->up == 1 &&
                b.call.game()->down == 1 && b.call.game()->other == 1 &&
                b.call.game()->ignored == 1,
            "Keys must be recorded for the player who pressed them");

    // Snake's reply does nothing, Pong's own ends the match once for both.
    f.mapper.sendGameOver(f.protocol, GameId::snake);
    require(f.match.open() && a.played.size() == 1, "Snake's game over ended a Pong match");
    f.mapper.sendGameOver(f.protocol, GameId::pong);
    f.mapper.sendGameOver(f.protocol, GameId::pong);
    require(a.played == Sounds{starts_left, game_over} &&
                b.played == Sounds{starts_right, game_over},
            "Both must hear game over exactly once");
    require(a.background_stops == 1 && b.background_stops == 1, "Music not stopped");
    require(!f.match.open(), "Seats must stay closed during the announcement");
    f.left().keyPressed('2');
    f.mapper.expectNothing();

    f.left().audioFinished(game_over);
    require(a.hangups == 1 && b.hangups == 0, "Each player must hear the end");
    require(!f.match.open(), "Seats must stay closed until both have left");
    f.right().audioFinished(game_over);
    require(b.hangups == 1 && f.match.open(), "Seats must open after the last player");
    require(a.call.result() == CallRecord::Result::game_over &&
                b.call.result() == CallRecord::Result::game_over,
            "Finished match recorded with the wrong result");
    f.match.settle();
    f.mapper.expectNothing(); // the match had already ended: no stop
}

void checkOpponentLeaves() {
    Fixture f;
    FakeClient a, b, c;
    f.start(a, b);
    detach(a);
    f.expectStop();
    require(b.hangups == 0 && f.match.open(), "The other player must stay for a new match");
    require(b.background_stops == 1, "Music must stop with the match");
    require(!f.timeouts.deadline(f.right()), "Countdown must stop with the match");
    require(a.call.result() == CallRecord::Result::left_game, "Wrong result for the leaver");
    require(b.call.game()->opponents_left == 1 && a.call.game()->opponents_left == 0,
            "Leaving opponent recorded for the wrong player");
    f.right().keyPressed('2');
    f.mapper.expectNothing();

    // The next caller takes the free side. The late reply to the stop is ignored.
    attach(f.left(), c);
    require(b.played == Sounds{starts_right, opponent_left} && c.played == Sounds{starts_left},
            "Only the remaining player hears that the opponent has left");
    f.mapper.expect("/pong/ready");
    f.mapper.sendGameOver(f.protocol, GameId::pong);
    require(c.played.size() == 1 && f.match.open(), "Late reply ended the new match");
    f.left().audioFinished(starts_left);
    f.right().audioFinished(opponent_left);
    require(b.played.back() == starts_right, "Remaining player must hear the side again");
    f.left().keyPressed('2');
    f.mapper.expectNothing();
    f.right().audioFinished(starts_right);
    f.right().keyPressed('2');
    f.mapper.expect("/pong/right/up");
    detach(b);
    detach(c);
    f.expectStop();
}

void checkNotStarted() {
    // MadMapper already shows the match, so it has to be stopped.
    Fixture f;
    FakeClient a, b, c, d;
    attach(f.left(), a);
    detach(a); // never had an opponent
    f.match.settle();
    f.mapper.expectNothing();
    attach(f.left(), a);
    attach(f.right(), b);
    f.mapper.expect("/pong/ready");
    detach(b); // during the announcement
    detach(a); // back to waiting
    f.expectStop();
    require(f.match.open(), "Empty match must be open");
    f.begin(c, d);
    require(d.played == Sounds{starts_right}, "New player heard about an old opponent");
    detach(d); // before the first direction
    detach(c);
    f.expectStop();
    const auto later = MapperWatch::Clock::now() + MapperWatch::reply_timeout;
    require(!f.watch.poll(later), "A match that had not started has no reply to wait for");
}

void checkTimeouts() {
    {
        // Each player has their own countdown. It starts after the announcements, which
        // may take longer, and only the player's own keys restart it.
        Fixture f;
        FakeClient a, b;
        const auto joined = std::chrono::steady_clock::now();
        attach(f.left(), a);
        attach(f.right(), b);
        f.mapper.expect("/pong/ready");
        require(expiresAfter(f.timeouts, f.left(), joined, 60) &&
                    expiresAfter(f.timeouts, f.right(), joined, 60),
                "Announcements not limited");
        f.left().audioFinished(starts_left);
        const auto pressed = std::chrono::steady_clock::now();
        f.left().keyPressed('2');
        f.mapper.expectNothing();
        require(expiresAfter(f.timeouts, f.left(), pressed, 60),
                "Key started the countdown during the announcements");
        const auto finished = std::chrono::steady_clock::now();
        f.right().audioFinished(starts_right);
        require(expiresAfter(f.timeouts, f.left(), finished, 37) &&
                    expiresAfter(f.timeouts, f.right(), finished, 37),
                "Countdowns not started after the announcements");
        const auto ready = *f.timeouts.deadline(f.right());
        f.left().keyPressed('2');
        f.mapper.expect("/pong/left/up");
        require(*f.timeouts.deadline(f.right()) == ready && *f.timeouts.deadline(f.left()) > ready,
                "A key must restart only the countdown of its player");
        f.right().timeoutExpired();
        f.expectStop();
        require(b.hangups == 1 && a.hangups == 0, "Only the idle player must be hung up");
        require(b.call.result() == CallRecord::Result::game_timeout, "Wrong result for idling");
        detach(a);
    }
    {
        // An announcement that never finishes, e.g. on hold, does not keep the match.
        Fixture f;
        FakeClient a, b;
        attach(f.left(), a);
        attach(f.right(), b);
        f.mapper.expect("/pong/ready");
        f.left().audioFinished(starts_left);
        f.right().timeoutExpired();
        f.expectStop();
        require(b.hangups == 1 && b.call.result() == CallRecord::Result::start_timeout,
                "Stalled announcement must hang up the player");
        require(a.hangups == 0 && !f.timeouts.deadline(f.left()),
                "The other player must stay without a countdown");
        detach(a);
    }
    {
        // Hearing that the opponent left, then the start, is not limited to the countdown.
        Fixture f;
        FakeClient a, b, c;
        f.start(a, b);
        detach(b);
        f.expectStop();
        const auto joined = std::chrono::steady_clock::now();
        attach(f.right(), c);
        require(a.played.back() == opponent_left, "Lost opponent not announced");
        require(expiresAfter(f.timeouts, f.left(), joined, 60), "opponent_left not limited");
        const auto next = std::chrono::steady_clock::now();
        f.left().audioFinished(AudioKey::opponent_left);
        require(expiresAfter(f.timeouts, f.left(), next, 60),
                "Start after opponent_left not limited");
        detach(c);
        detach(a);
    }
    {
        // The end announcement gets its own time.
        Fixture f;
        FakeClient a, b;
        f.start(a, b);
        const auto before = *f.timeouts.deadline(f.right());
        f.mapper.sendGameOver(f.protocol, GameId::pong);
        require(*f.timeouts.deadline(f.right()) > before, "Countdown must restart at game over");
        detach(a);
        detach(b);
    }
    {
        // 0 turns the countdowns off.
        Fixture f(0);
        FakeClient a, b;
        f.start(a, b);
        require(!f.timeouts.deadline(f.left()) && !f.timeouts.deadline(f.right()),
                "Countdown started although it is off");
        detach(a);
        detach(b);
    }
}

void checkWatch() {
    Fixture f;
    FakeClient a, b;
    f.start(a, b);
    detach(a);
    f.expectStop();
    const auto later = MapperWatch::Clock::now() + MapperWatch::reply_timeout;
    require(f.watch.poll(later) == MapperWatch::Change::silent, "Unanswered stop not noticed");
    f.mapper.sendGameOver(f.protocol, GameId::pong);
    require(f.watch.poll(later) == MapperWatch::Change::responding, "Reply not noticed");
    detach(b);
}

// The match behind a real queue, connected as in sip.cpp.
struct LineFixture {
    LineFixture() {
        protocol.sendMessage({"/test/probe", {}});
        mapper.expect("/test/probe");
        const auto match = std::make_shared<PongMatch>(protocol, timeouts, watch, 37);
        queue.emplace(CallQueue::Seats{PongMatch::seats(match), [match]() { return match->open(); },
                                       [match]() { match->settle(); }},
                      [this](bool) { return std::make_shared<SilentLogic>(timeouts); });
    }
    // Two callers are matched and hear how to play.
    void match(FakeCall &a, FakeCall &b) {
        queue->add(a);
        queue->add(b);
        mapper.expect("/pong/ready");
    }
    void start(FakeCall &a, FakeCall &b) {
        match(a, b);
        a.finishAudio();
        b.finishAudio();
        a.press('2');
        mapper.expect("/pong/left/up");
    }
    void expectOnly(const char *address) {
        mapper.expect(address);
        queue->update();
        mapper.expectNothing();
    }

    FakeMapper mapper;
    OSCTransport transport{{AddressFamily::ipv4, "127.0.0.1", 0, "127.0.0.1", mapper.port()}};
    GameProtocol protocol{transport};
    TimeoutManager timeouts;
    MapperWatch watch;
    std::optional<CallQueue> queue;
};

void checkLineWaits() {
    // Somebody without an opponent does not reach the game.
    LineFixture f;
    FakeCall a, b, c;
    f.queue->add(a);
    a.press('2');
    a.press('8');
    f.mapper.expectNothing();
    f.queue->add(b);
    f.mapper.expect("/pong/ready");
    f.queue->add(c);
    a.finishAudio();
    b.finishAudio();
    c.press('2');
    f.queue->update();
    f.mapper.expectNothing(); // neither a key nor a second ready
    b.press('8');
    f.mapper.expect("/pong/right/down");
}

void checkLineEnds() {
    {
        // Both hang up shortly after each other.
        LineFixture f;
        FakeCall a, b;
        f.start(a, b);
        a.remoteHangUp();
        f.queue->update();
        f.mapper.expect("/pong/stop");
        b.remoteHangUp();
        f.queue->update();
        f.mapper.expectNothing();
    }
    {
        // Both hang up at once.
        LineFixture f;
        FakeCall a, b;
        f.start(a, b);
        a.remoteHangUp();
        b.remoteHangUp();
        f.queue->update();
        f.expectOnly("/pong/stop");
    }
    {
        // During the announcements.
        LineFixture f;
        FakeCall a, b;
        f.match(a, b);
        a.finishAudio();
        b.remoteHangUp();
        f.queue->update();
        f.expectOnly("/pong/stop");
        a.remoteHangUp();
        f.queue->update();
        f.mapper.expectNothing();
    }
    {
        // Nobody ever presses a key. The first one to run out of time is hung up, which
        // ends the match: the other one waits for a new opponent.
        LineFixture f;
        FakeCall a, b;
        f.match(a, b);
        a.finishAudio();
        b.finishAudio();
        a.timeout();
        f.queue->update();
        f.expectOnly("/pong/stop");
        require(a.ended && !b.ended && !f.timeouts.deadline(*b.logic()),
                "The other player must wait without a countdown");
        b.remoteHangUp();
        f.queue->update();
        f.mapper.expectNothing();
        const auto later = MapperWatch::Clock::now() + MapperWatch::reply_timeout;
        require(!f.watch.poll(later), "No reply comes for a match that had not started");
    }
}

void checkLineMovesUp() {
    {
        // The next caller takes the free seat at once: ready replaces the match.
        LineFixture f;
        FakeCall a, b, c;
        f.start(a, b);
        f.queue->add(c);
        a.remoteHangUp();
        f.queue->update();
        f.expectOnly("/pong/ready");
        require(b.playing == opponent_left && c.playing == starts_left, "New match not announced");
        const auto later = MapperWatch::Clock::now() + MapperWatch::reply_timeout;
        require(!f.watch.poll(later), "No reply comes for a match that was replaced");
        // The stop of the first match must not come back with the second one's.
        c.remoteHangUp();
        f.queue->update();
        f.expectOnly("/pong/stop");
    }
    {
        // The whole pair is replaced at once.
        LineFixture f;
        FakeCall a, b, c, d;
        f.start(a, b);
        f.queue->add(c);
        f.queue->add(d);
        a.remoteHangUp();
        b.remoteHangUp();
        f.queue->update();
        f.expectOnly("/pong/ready");
        c.remoteHangUp();
        d.remoteHangUp();
        f.queue->update();
        f.expectOnly("/pong/stop");
    }
    {
        // After a finished match, the phones confirm the end only once the next pair plays.
        LineFixture f;
        FakeCall a, b, c, d;
        f.start(a, b);
        f.queue->add(c);
        f.queue->add(d);
        f.mapper.sendGameOver(f.protocol, GameId::pong);
        a.finishAudio();
        f.queue->update();
        f.mapper.expectNothing();
        b.finishAudio();
        f.queue->update();
        f.expectOnly("/pong/ready");
        for (auto *old : {&a, &b}) {
            old->remoteHangUp();
            old->setLogic(nullptr);
            f.queue->remove(*old);
            f.queue->update();
        }
        f.mapper.expectNothing();
        require(c.playing == starts_left && d.playing == starts_right, "New pair was disturbed");
    }
}

void checkLineCloses() {
    {
        // Another game is switched on.
        LineFixture f;
        FakeCall a, b, c;
        f.match(a, b);
        f.queue->add(c);
        f.queue->dismiss([&f]() { return std::make_shared<SilentLogic>(f.timeouts); });
        f.expectOnly("/pong/stop");
    }
    {
        // EventGamer is stopped: the calls lose their logic, then the queue goes.
        LineFixture f;
        FakeCall a, b;
        f.match(a, b);
        f.queue->clear();
        a.setLogic(nullptr);
        b.setLogic(nullptr);
        f.queue.reset();
        f.mapper.expect("/pong/stop");
        f.mapper.expectNothing();
    }
}

void checkSeats() {
    // The seats keep the match alive, also while a call still has one of them.
    Fixture f;
    auto match = std::make_shared<PongMatch>(f.protocol, f.timeouts, f.watch, 37);
    auto seats = PongMatch::seats(match);
    require(seats.size() == 2 && seats[0].get() == &match->seat(Side::left) &&
                seats[1].get() == &match->seat(Side::right),
            "Seats must be left, then right");
    const std::weak_ptr<PongMatch> alive = match;
    match.reset();
    seats.erase(seats.begin());
    require(!alive.expired(), "Match destroyed while a seat is in use");
    seats.clear();
    require(alive.expired(), "Match not destroyed with its last seat");
}

} // namespace

int main() {
    try {
        checkMatch();
        checkOpponentLeaves();
        checkNotStarted();
        checkTimeouts();
        checkWatch();
        checkLineWaits();
        checkLineEnds();
        checkLineMovesUp();
        checkLineCloses();
        checkSeats();
        std::cout << "Pong match checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
