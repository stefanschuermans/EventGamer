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
#include "game_logic.h"
#include "game_test_support.h"
#include "mapper_watch.h"

#include <iostream>
#include <memory>
#include <optional>

using namespace eventgamer;

namespace {

// Snake behind a real queue, connected as in sip.cpp.
struct LineFixture {
    LineFixture() {
        const auto game = std::make_shared<GameLogic>(protocol, timeouts, watch, 37);
        queue.emplace(CallQueue::Seats{{game}, [] { return true; }, [game] { game->settle(); }},
                      [this](bool) { return std::make_shared<SilentLogic>(timeouts); });
    }
    void start(FakeCall &player) {
        queue->add(player);
        mapper.expect("/snake/ready");
        player.finishAudio();
        player.press('2');
        mapper.expect("/snake/up");
    }
    void expectOnly(const char *address) {
        mapper.expect(address);
        queue->update();
        mapper.expectNothing();
    }
    bool replyMissing() {
        return watch.poll(MapperWatch::Clock::now() + MapperWatch::reply_timeout).has_value();
    }

    FakeMapper mapper;
    OSCTransport transport{{AddressFamily::ipv4, "127.0.0.1", 0, "127.0.0.1", mapper.port()}};
    GameProtocol protocol{transport};
    TimeoutManager timeouts;
    MapperWatch watch;
    std::optional<CallQueue> queue;
};

void checkLine() {
    {
        // Only the player reaches the game, and only after the announcement.
        LineFixture f;
        FakeCall a, b;
        f.queue->add(a);
        f.mapper.expect("/snake/ready");
        f.queue->add(b);
        a.press('2');
        b.press('2');
        f.queue->update();
        f.mapper.expectNothing();
        // Hanging up during the announcement: the next caller replaces the player.
        a.remoteHangUp();
        f.queue->update();
        f.expectOnly("/snake/ready");
        // Nobody is left.
        b.remoteHangUp();
        f.queue->update();
        f.expectOnly("/snake/stop");
        require(!f.replyMissing(), "No reply comes for a game that had not started");
    }
    {
        // The next caller takes over a running game: ready replaces it.
        LineFixture f;
        FakeCall a, b;
        f.start(a);
        f.queue->add(b);
        a.remoteHangUp();
        f.queue->update();
        f.expectOnly("/snake/ready");
        require(b.playing == AudioKey::game_starts, "Next player hears no announcement");
        require(!f.replyMissing(), "No reply comes for a game that was replaced");
        // The late end of the previous call does not disturb the new player.
        a.setLogic(nullptr);
        f.queue->remove(a);
        f.queue->update();
        f.mapper.expectNothing();
    }
    {
        // Never pressing a key: hung up, one stop.
        LineFixture f;
        FakeCall a;
        f.queue->add(a);
        f.mapper.expect("/snake/ready");
        a.finishAudio();
        a.timeout();
        require(a.ended, "Silent player not hung up");
        f.queue->update();
        f.expectOnly("/snake/stop");
    }
    {
        // Leaving a running game with nobody waiting: the stop is answered.
        LineFixture f;
        FakeCall a;
        f.start(a);
        a.remoteHangUp();
        f.queue->update();
        f.expectOnly("/snake/stop");
        require(f.replyMissing(), "Unanswered stop of a running game not noticed");
    }
    {
        // After game over there is nothing to stop.
        LineFixture f;
        FakeCall a, b;
        f.protocol.sendMessage({"/test/probe", {}});
        f.mapper.expect("/test/probe");
        f.start(a);
        f.queue->add(b);
        f.mapper.sendGameOver(f.protocol);
        a.finishAudio();
        require(a.ended, "Not hung up after game over");
        f.queue->update();
        f.expectOnly("/snake/ready");
    }
    {
        // Another game is switched on.
        LineFixture f;
        FakeCall a, b;
        f.queue->add(a);
        f.mapper.expect("/snake/ready");
        f.queue->add(b);
        f.queue->dismiss([&f] { return std::make_shared<SilentLogic>(f.timeouts); });
        f.expectOnly("/snake/stop");
    }
    {
        // EventGamer is stopped.
        LineFixture f;
        FakeCall a;
        f.queue->add(a);
        f.mapper.expect("/snake/ready");
        f.queue->clear();
        a.setLogic(nullptr);
        f.queue.reset();
        f.mapper.expect("/snake/stop");
        f.mapper.expectNothing();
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
        GameLogic game(protocol, timeout_manager, mapper_watch, 20);
        // Let the fake mapper learn EventGamer's address for its replies.
        protocol.sendMessage({"/test/probe", {}});
        mapper.expect("/test/probe");
        // The board appears as soon as somebody plays.
        const auto join = [&mapper](GameLogic &logic, FakeClient &player) {
            attach(logic, player);
            mapper.expect("/snake/ready");
        };
        // Nobody else takes over: the stop is sent once the queue has settled.
        const auto expectStop = [&mapper](GameLogic &logic) {
            mapper.expectNothing();
            logic.settle();
            mapper.expect("/snake/stop");
            logic.settle();
            mapper.expectNothing();
        };

        {
            // Directions wait for the announcement.
            FakeClient player;
            join(game, player);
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
            expectStop(game);
            require(player.hangups == 0, "Detaching must not hang up");
            // The unanswered stop is noticed, and so is the next reply.
            const auto later = MapperWatch::Clock::now() + MapperWatch::reply_timeout;
            require(mapper_watch.poll(later) == MapperWatch::Change::silent,
                    "Missing reply to the stop not noticed");
            mapper.sendGameOver(protocol, GameId::pong);
            require(!mapper_watch.poll(later), "Reply of the other game taken for Snake's");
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
            // MadMapper already shows the game of a player who never started it, but it
            // does not answer the stop.
            FakeClient player;
            join(game, player);
            game.audioFinished(AudioKey::game_starts);
            detach(player);
            expectStop(game);
            require(!mapper_watch.poll(MapperWatch::Clock::now() + MapperWatch::reply_timeout),
                    "Waiting for a reply that never comes");
        }

        {
            // Game over is accepted once; duplicates are ignored.
            FakeClient player;
            join(game, player);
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
            game.settle();
            mapper.expectNothing();
        }

        {
            // A stale game over from the previous player's stop is ignored.
            FakeClient previous;
            join(game, previous);
            game.audioFinished(AudioKey::game_starts);
            game.keyPressed('6');
            mapper.expect("/snake/right");
            detach(previous);
            expectStop(game);

            FakeClient next;
            join(game, next);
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
            expectStop(game);
        }

        {
            // The no-input timeout comes from the config. It starts after the
            // announcement, which may take longer, and restarts with every key.
            // This logic takes over the OSC replies from the one above.
            GameLogic timed(protocol, timeout_manager, mapper_watch, 37);
            FakeClient player;
            auto before = std::chrono::steady_clock::now();
            join(timed, player);
            require(expiresAfter(timeout_manager, timed, before, 60),
                    "Announcement not limited for a new player");
            before = std::chrono::steady_clock::now();
            timed.keyPressed('2');
            mapper.expectNothing();
            require(expiresAfter(timeout_manager, timed, before, 60),
                    "Key started the configured timeout during the announcement");
            before = std::chrono::steady_clock::now();
            timed.audioFinished(AudioKey::game_starts);
            require(expiresAfter(timeout_manager, timed, before, 37),
                    "Configured timeout not started after the announcement");
            before = std::chrono::steady_clock::now();
            timed.keyPressed('2');
            mapper.expect("/snake/up");
            require(expiresAfter(timeout_manager, timed, before, 37),
                    "Configured timeout not restarted by a key");
            timed.timeoutExpired();
            expectStop(timed);
            require(player.hangups == 1 && player.call.result() == CallRecord::Result::game_timeout,
                    "Timeout must hang up the player");
            require(!timeout_manager.deadline(timed), "Timeout left running after the player");
        }

        {
            // An announcement that never finishes, e.g. on hold, does not keep the game.
            GameLogic timed(protocol, timeout_manager, mapper_watch, 37);
            FakeClient player;
            join(timed, player);
            timed.timeoutExpired();
            expectStop(timed);
            require(player.hangups == 1 &&
                        player.call.result() == CallRecord::Result::start_timeout,
                    "Stalled announcement must hang up the player");
        }

        {
            // 0 turns the timeout off; the game works as usual.
            GameLogic untimed(protocol, timeout_manager, mapper_watch, 0);
            FakeClient player;
            join(untimed, player);
            require(!timeout_manager.deadline(untimed), "Timeout started although it is off");
            untimed.audioFinished(AudioKey::game_starts);
            require(!timeout_manager.deadline(untimed),
                    "Announcement started the timeout although it is off");
            untimed.keyPressed('4');
            mapper.expect("/snake/left");
            untimed.keyPressed('5');
            require(!timeout_manager.deadline(untimed),
                    "Key started the timeout although it is off");
            detach(player);
            expectStop(untimed);
            require(player.hangups == 0, "Player hung up although the timeout is off");
        }

        checkLine();

        std::cout << "Game logic checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
