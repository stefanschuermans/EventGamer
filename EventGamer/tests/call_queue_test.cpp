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
#include "call_record.h"
#include "logic.h"
#include "timeout_manager.h"

#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace eventgamer;

namespace {

void require(bool condition, const std::string &message) {
    if (!condition)
        throw std::runtime_error(message);
}

// Records what the queue does to it.
class FakeLogic final : public Logic {
  public:
    explicit FakeLogic(TimeoutManager &timeouts, bool is_returning = false)
        : Logic(timeouts), returning(is_returning) {}
    void keyPressed(char) override {}
    void clientAttached() override { position_at_attach = position; }
    void clientDetaching() override { ++detaches; }
    void audioFinished(AudioKey) override {}
    void setQueuePosition(unsigned int new_position) override { position = new_position; }
    void timeoutExpired() override {}
    Client *client() const { return client_; }

    const bool returning;
    unsigned int position = 0;
    std::optional<unsigned int> position_at_attach;
    unsigned int detaches = 0;
};

// Stands in for ActiveCall. Ending the call, from either side, takes it out of
// line, but the queue cannot tell whether the phone has confirmed.
class FakeMember final : public QueueMember {
  public:
    void playAudio(AudioKey) override {}
    void playBackground(AudioKey) override {}
    void stopBackground() override {}
    void hangUp() override {
        ++hangups;
        ended = true;
        call.ended();
        setLogic(nullptr);
    }
    CallRecord &record() override { return call; }
    bool inQueue() const override { return !ended; }
    bool onHold() const override { return held; }
    const std::shared_ptr<Logic> &logic() const override { return logic_; }
    void setLogic(std::shared_ptr<Logic> next) override {
        if (auto previous = logic_)
            previous->clientDetach();
        logic_ = std::move(next);
        if (auto current = logic_)
            current->clientAttach(*this);
    }

    // The phone hangs up: the logic stays attached until the queue detaches it.
    void remoteHangUp() {
        ended = true;
        call.ended();
    }
    FakeLogic &queueLogic() const {
        auto *logic = dynamic_cast<FakeLogic *>(logic_.get());
        require(logic != nullptr, "Caller has no queue logic");
        return *logic;
    }

    CallRecord call;
    bool ended = false;
    bool held = false;
    unsigned int hangups = 0;

  private:
    std::shared_ptr<Logic> logic_;
};

struct Fixture {
    TimeoutManager timeouts;
    std::shared_ptr<FakeLogic> game = std::make_shared<FakeLogic>(timeouts);
    CallQueue queue{{{game}}, [this](bool returning) {
                        return std::make_shared<FakeLogic>(timeouts, returning);
                    }};

    bool plays(const FakeMember &member) const {
        return game->client() == &member && member.logic() == game;
    }
};

// A game for two, such as Pong.
struct PairFixture {
    TimeoutManager timeouts;
    std::shared_ptr<FakeLogic> left = std::make_shared<FakeLogic>(timeouts);
    std::shared_ptr<FakeLogic> right = std::make_shared<FakeLogic>(timeouts);
    bool open = true;
    // Who had the seats when the queue last said that they are settled.
    unsigned int settled = 0;
    Client *settled_left = nullptr;
    Client *settled_right = nullptr;
    CallQueue queue{
        {{left, right},
         [this] { return open; },
         [this] {
             ++settled;
             settled_left = left->client();
             settled_right = right->client();
         }},
        [this](bool returning) { return std::make_shared<FakeLogic>(timeouts, returning); }};

    bool play(const FakeMember &left_player, const FakeMember &right_player) const {
        return left->client() == &left_player && left_player.logic() == left &&
               right->client() == &right_player && right_player.logic() == right;
    }
    bool empty() const { return !left->client() && !right->client(); }
};

unsigned int joinedAt(const FakeMember &member) { return member.call.queue()->position; }

void checkJoining() {
    Fixture f;
    FakeMember a, b, c;
    f.queue.add(a);
    require(f.plays(a) && joinedAt(a) == 0, "First caller must play at once");
    f.queue.add(b);
    f.queue.add(c);
    require(b.queueLogic().position_at_attach == 1u && joinedAt(b) == 1,
            "Second caller must know position 1 before attaching");
    require(c.queueLogic().position_at_attach == 2u && joinedAt(c) == 2,
            "Third caller must know position 2 before attaching");
    f.queue.update();
    require(f.plays(a) && f.game->detaches == 0, "Nothing changed, yet the player changed");
}

void checkPlayerHungUpByUs() {
    Fixture f;
    FakeMember a, b, c;
    f.queue.add(a);
    f.queue.add(b);
    f.queue.add(c);
    a.hangUp(); // game over: the phone has not confirmed yet
    f.queue.update();
    require(f.plays(b), "Next caller must play without waiting for the phone");
    require(c.queueLogic().position == 1, "Others must move up");
    require(!a.logic(), "Game must not stay with the ended call");
}

void checkJoiningAfterHangUp() {
    // Bug 2: someone joins before the main loop noticed the end of the game.
    Fixture f;
    FakeMember a, b;
    f.queue.add(a);
    f.queue.add(b);
    a.hangUp();
    FakeMember c;
    f.queue.add(c);
    require(!a.logic(), "Game attached to the ended call again");
    require(f.plays(b), "Next caller must play");
    require(joinedAt(c) == 1 && c.queueLogic().position_at_attach == 1u,
            "Ended call still counted as ahead");
}

void checkRemoteHangUp() {
    Fixture f;
    FakeMember a, b;
    f.queue.add(a);
    f.queue.add(b);
    a.remoteHangUp();
    f.queue.update();
    require(!a.logic() && f.game->detaches == 1, "Game not detached from the dropped call");
    require(f.plays(b), "Next caller must play after a remote hang-up");

    // A waiting caller hanging up moves the callers behind.
    FakeMember c, d;
    f.queue.add(c);
    f.queue.add(d);
    c.remoteHangUp();
    f.queue.update();
    require(!c.logic() && d.queueLogic().position == 1, "Waiting caller not removed");
    require(f.plays(b), "Player must not change");
}

void checkHold() {
    {
        // On hold when it is the caller's turn: dropped, next caller plays.
        Fixture f;
        FakeMember a, b, c;
        f.queue.add(a);
        f.queue.add(b);
        f.queue.add(c);
        b.held = true;
        f.queue.update();
        require(b.hangups == 0 && b.logic(), "Held caller further back must wait");
        a.hangUp();
        f.queue.update();
        require(b.hangups == 1 && !b.logic(), "Held caller not dropped at its turn");
        require(b.call.result() == CallRecord::Result::on_hold, "Wrong result for hold");
        require(f.plays(c), "Caller behind the held one must play at once");
    }
    {
        // Two held callers in a row are both skipped.
        Fixture f;
        FakeMember a, b, c, d;
        f.queue.add(a);
        f.queue.add(b);
        f.queue.add(c);
        f.queue.add(d);
        b.held = true;
        c.held = true;
        a.hangUp();
        f.queue.update();
        require(b.hangups == 1 && c.hangups == 1, "Held callers not dropped");
        require(f.plays(d), "First caller not on hold must play");
    }
    {
        // A player putting the game on hold is dropped and the game stopped.
        Fixture f;
        FakeMember a, b;
        f.queue.add(a);
        f.queue.add(b);
        a.held = true;
        f.queue.update();
        require(a.hangups == 1 && f.game->detaches == 1, "Held player not dropped");
        require(a.call.result() == CallRecord::Result::on_hold, "Wrong result for held player");
        require(f.plays(b), "Next caller must play after a held player");
    }
    {
        // The only caller on hold leaves an empty queue.
        Fixture f;
        FakeMember a;
        f.queue.add(a);
        a.held = true;
        f.queue.update();
        require(a.hangups == 1 && f.queue.size() == 0, "Held single caller not dropped");
    }
}

void checkRemove() {
    Fixture f;
    FakeMember a, b;
    f.queue.add(a);
    f.queue.add(b);
    f.queue.remove(b);
    require(f.queue.size() == 1, "Call not removed");
    f.queue.remove(b);
    require(f.queue.size() == 1, "Removing twice must do nothing");
}

void checkDismiss() {
    PairFixture f;
    FakeMember a, b, c, gone;
    f.queue.add(a);
    f.queue.add(b);
    f.queue.add(c);
    f.queue.add(gone);
    gone.remoteHangUp();
    std::vector<std::shared_ptr<FakeLogic>> told;
    f.queue.dismiss([&]() {
        told.push_back(std::make_shared<FakeLogic>(f.timeouts));
        return told.back();
    });
    require(f.empty() && f.queue.size() == 0, "Dismissing must end the game and empty the line");
    require(told.size() == 3 && a.logic() == told[0] && b.logic() == told[1] &&
                c.logic() == told[2],
            "Every connected call must get the new logic");
    require(!gone.logic(), "Ended call must lose its logic");
    f.queue.update();
    require(a.logic() == told[0], "Dismissed call must not come back into the line");
}

void checkPairJoins() {
    PairFixture f;
    FakeMember a, b, c, d;
    f.queue.add(a);
    require(f.empty() && a.queueLogic().position_at_attach == 0u, "Single caller must wait");
    require(!a.queueLogic().returning && joinedAt(a) == 0, "Single caller is no returning player");
    f.queue.update();
    require(f.empty(), "Single caller must not play against nobody");
    f.queue.add(b);
    require(f.play(a, b), "Second caller must start the game for both");
    require(joinedAt(b) == 1, "Calls ahead recorded wrongly");
    f.queue.add(c);
    f.queue.add(d);
    require(c.queueLogic().position_at_attach == 1u && d.queueLogic().position_at_attach == 2u,
            "Positions must count the waiting callers only");
    f.queue.update();
    require(f.play(a, b) && f.left->detaches == 0 && f.right->detaches == 0,
            "Nothing changed, yet the players changed");
}

void checkPairEnds() {
    // Both hear the end of the game and are hung up one after the other.
    PairFixture f;
    FakeMember a, b, c, d;
    f.queue.add(a);
    f.queue.add(b);
    f.queue.add(c);
    f.open = false;
    a.hangUp();
    f.queue.update();
    require(!f.left->client() && f.right->client() == &b, "Nobody may join a finished game");
    require(c.queueLogic().position == 1, "First waiting caller must be at position 1");
    f.queue.add(d);
    require(!f.left->client() && d.queueLogic().position == 2, "Newcomer joined a finished game");
    b.hangUp();
    f.open = true; // the last player has left
    f.queue.update();
    require(f.play(c, d), "Next two callers must play");
}

void checkPairLastPlayer() {
    // After the game, the last waiting caller has to wait for an opponent.
    PairFixture f;
    FakeMember a, b, c;
    f.queue.add(a);
    f.queue.add(b);
    f.queue.add(c);
    a.hangUp();
    b.hangUp();
    f.queue.update();
    require(f.empty() && c.queueLogic().position == 0, "Last caller must wait for an opponent");
}

void checkOpponentLeaves() {
    {
        // The next caller takes the free side, whichever it is.
        PairFixture f;
        FakeMember a, b, c, d;
        f.queue.add(a);
        f.queue.add(b);
        f.queue.add(c);
        f.queue.add(d);
        a.remoteHangUp();
        f.queue.update();
        require(f.play(c, b), "Next caller must take the left side");
        require(f.right->detaches == 0, "Remaining player must stay");
        require(d.queueLogic().position == 1, "Others must move up");
        b.remoteHangUp();
        f.queue.update();
        require(f.play(c, d), "Next caller must take the right side");
    }
    {
        // With nobody waiting, the player waits again and keeps the side.
        PairFixture f;
        FakeMember a, b, c;
        f.queue.add(a);
        f.queue.add(b);
        a.remoteHangUp();
        f.queue.update();
        require(f.empty(), "Remaining player must not play alone");
        require(b.queueLogic().returning && b.queueLogic().position_at_attach == 0u,
                "Remaining player must wait for an opponent");
        const auto waiting = b.logic();
        f.queue.update();
        require(b.logic() == waiting, "Waiting player must not start over");
        f.queue.add(c);
        require(f.play(c, b), "Waiting player must keep the right side");
        require(!f.left->returning, "Newcomer is no returning player");
    }
    {
        // Both leave at once.
        PairFixture f;
        FakeMember a, b, c, d;
        f.queue.add(a);
        f.queue.add(b);
        a.remoteHangUp();
        b.remoteHangUp();
        f.queue.add(c);
        f.queue.add(d);
        require(f.play(c, d), "New pair must play after both left");
    }
}

void checkPairHold() {
    {
        // A player on hold is dropped, the opponent plays the next caller.
        PairFixture f;
        FakeMember a, b, c;
        f.queue.add(a);
        f.queue.add(b);
        f.queue.add(c);
        b.held = true;
        f.queue.update();
        require(b.hangups == 1 && b.call.result() == CallRecord::Result::on_hold,
                "Held player not dropped");
        require(f.play(a, c), "Next caller must replace the held player");
    }
    {
        // Waiting for an opponent on hold is fine until one comes.
        PairFixture f;
        FakeMember a, b, c;
        f.queue.add(a);
        a.held = true;
        f.queue.update();
        require(a.hangups == 0, "Held caller must wait: it is not its turn");
        f.queue.add(b);
        require(a.hangups == 1 && b.hangups == 0, "Held caller not dropped at its turn");
        require(f.empty() && b.queueLogic().position == 0, "Newcomer must wait for an opponent");
        f.queue.add(c);
        require(f.play(b, c), "Callers behind the held one must play");
    }
    {
        // While a finished game says goodbye, it is nobody's turn.
        PairFixture f;
        FakeMember a, b, c;
        f.queue.add(a);
        f.queue.add(b);
        f.queue.add(c);
        f.open = false;
        a.hangUp();
        c.held = true;
        f.queue.update();
        require(c.hangups == 0, "Held caller dropped before its turn");
    }
}

void checkSettled() {
    // The game hears about its seats only after the next caller got the free one.
    PairFixture f;
    FakeMember a, b, c;
    f.queue.add(a);
    require(f.settled > 0 && !f.settled_left && !f.settled_right, "Empty seats not settled");
    f.queue.add(b);
    f.queue.add(c);
    a.remoteHangUp();
    f.queue.update();
    require(f.settled_left == &c && f.settled_right == &b, "Settled before the seat was taken");
    c.remoteHangUp();
    f.queue.update();
    require(!f.settled_left && !f.settled_right, "Settled before the last player went to wait");
    const auto before = f.settled;
    f.queue.dismiss([&f]() { return std::make_shared<FakeLogic>(f.timeouts); });
    require(f.settled == before + 1, "Seats not settled after dismissing everybody");
}

} // namespace

int main() {
    try {
        checkJoining();
        checkPlayerHungUpByUs();
        checkJoiningAfterHangUp();
        checkRemoteHangUp();
        checkHold();
        checkRemove();
        checkDismiss();
        checkPairJoins();
        checkPairEnds();
        checkPairLastPlayer();
        checkOpponentLeaves();
        checkPairHold();
        checkSettled();
        std::cout << "Call queue checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
