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

#pragma once

#include "call_queue.h"
#include "call_record.h"
#include "logic.h"

#include <pjsua2.hpp>

#include <atomic>
#include <memory>
#include <optional>

namespace eventgamer {

class ActiveCall final : public pj::Call, public QueueMember {
  public:
    ActiveCall(pj::Account &account, int call_id, const AudioConfig &audio);

    // Reads the caller from the incoming call and starts its record.
    void startRecord();

    void accept();
    // Ends the call with this SIP status unless it has already ended. It leaves
    // the queue at once; the logic stays attached until the queue detaches it.
    void end(int status_code);
    void processAudioEvents();
    // The call is over on the SIP side and can be destroyed.
    bool finished() const { return disconnected_; }

    void playAudio(AudioKey audio) override;
    void playBackground(AudioKey audio) override;
    void stopBackground() override;
    // Ends the call from EventGamer's side: detaches the logic, then hangs up.
    void hangUp() override;
    CallRecord &record() override { return record_; }

    bool inQueue() const override { return !ended_ && !disconnected_; }
    bool onHold() const override { return on_hold_; }
    const std::shared_ptr<Logic> &logic() const override { return logic_; }
    // Also stops every sound, so each logic starts in silence and never hears
    // about a sound of the previous one.
    void setLogic(std::shared_ptr<Logic> new_logic) override;

    void onCallState(pj::OnCallStateParam &parameter) override;
    void onCallMediaState(pj::OnCallMediaStateParam &parameter) override;
    void onDtmfEvent(pj::OnDtmfEventParam &parameter) override;

  private:
    class SoundPlayer final : public pj::AudioMediaPlayer {
      public:
        SoundPlayer(AudioKey key, bool repeat) : audio(key), loop(repeat) {}
        // pjsua2's destructor would remove the conference port twice, and PJSIP logs
        // the second attempt as a failure. Without the port number, only
        // pjsua_player_destroy() removes it, once.
        ~SoundPlayer() override { id = PJSUA_INVALID_ID; }
        // A looping player reaches EOF on every repetition and never completes.
        void onEof2() override {
            if (!loop)
                completed.store(true);
        }

        const AudioKey audio;
        const bool loop;
        std::atomic<bool> completed{false};
        // Conference slot this player was connected to, or -1. Main thread only.
        int sink = -1;
    };

    // A player for a configured sound, or null if it is not configured or fails.
    std::unique_ptr<SoundPlayer> createPlayer(AudioKey audio, bool loop);
    bool announcing() const { return announcement_ || unplayed_; }
    // Connects the announcement, or without one the background, to the call's
    // audio, and disconnects the background during announcements. Without active
    // audio, e.g. on hold, nothing is connected and the players do not advance.
    void connectCurrent();
    // Connects again after the call's audio changed: PJSIP may have replaced it.
    void reconnect();
    void disconnect(SoundPlayer &player);
    std::optional<pj::AudioMedia> activeAudio();

    AudioConfig audio_config_;
    CallRecord record_;
    std::shared_ptr<Logic> logic_;
    std::unique_ptr<SoundPlayer> announcement_;
    std::unique_ptr<SoundPlayer> background_;
    // An announcement that could not be played; reported as finished on the next pass.
    std::optional<AudioKey> unplayed_;
    bool ended_ = false;
    bool disconnected_ = false;
    bool on_hold_ = false;
};

} // namespace eventgamer
