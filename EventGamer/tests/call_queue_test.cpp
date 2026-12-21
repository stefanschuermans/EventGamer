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
    explicit FakeLogic(TimeoutManager &timeouts) : Logic(timeouts) {}
    void keyPressed(char) override {}
    void clientAttached() override { position_at_attach = position; }
    void clientDetaching() override { ++detaches; }
    void audioFinished(AudioKey) override {}
    void setQueuePosition(unsigned int new_position) override { position = new_position; }
    void timeoutExpired() override {}
    Client *client() const { return client_; }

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
    CallQueue queue{game, [this]() { return std::make_shared<FakeLogic>(timeouts); }};

    bool plays(const FakeMember &member) const {
        return game->client() == &member && member.logic() == game;
    }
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

} // namespace

int main() {
    try {
        checkJoining();
        checkPlayerHungUpByUs();
        checkJoiningAfterHangUp();
        checkRemoteHangUp();
        checkHold();
        checkRemove();
        std::cout << "Call queue checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
