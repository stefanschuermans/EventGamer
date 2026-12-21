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

#include "call.h"

#include <exception>
#include <iostream>
#include <utility>

namespace eventgamer {

ActiveCall::ActiveCall(pj::Account &account, int call_id, const AudioConfig &audio)
    : pj::Call(account, call_id), audio_config_(audio) {}

void ActiveCall::startRecord() {
    try {
        record_ = CallRecord(parse_caller(getInfo().remoteUri));
    } catch (const pj::Error &error) {
        // The call itself may still work: keep the record without a caller.
        std::cerr << "Warning: SIP call " << getId() << ": cannot read caller: " << error.info()
                  << std::endl;
    }
}

std::unique_ptr<ActiveCall::SoundPlayer> ActiveCall::createPlayer(AudioKey audio, bool loop) {
    const auto path = audio_config_.paths.find(audio);
    if (path == audio_config_.paths.end()) {
        return nullptr; // optional sound that is not configured
    }
    try {
        auto player = std::make_unique<SoundPlayer>(audio, loop);
        player->createPlayer(path->second.u8string(), loop ? 0 : PJMEDIA_FILE_NO_LOOP);
        return player;
    } catch (const pj::Error &error) {
        std::cerr << "Warning: SIP call " << getId() << ": cannot play audio: " << error.info()
                  << std::endl;
    } catch (const std::exception &error) {
        std::cerr << "Warning: SIP call " << getId() << ": cannot play audio: " << error.what()
                  << std::endl;
    }
    return nullptr;
}

void ActiveCall::playAudio(AudioKey audio) {
    if (disconnected_) {
        return;
    }
    // Replace the current announcement without reporting it.
    unplayed_.reset();
    announcement_ = createPlayer(audio, false);
    if (!announcement_) {
        unplayed_ = audio;
    }
    try {
        connectCurrent();
    } catch (const pj::Error &error) {
        std::cerr << "Warning: SIP call " << getId() << ": cannot play audio: " << error.info()
                  << std::endl;
        // Report it as finished, so the logic goes on with only the sound missing.
        announcement_.reset();
        unplayed_ = audio;
    }
}

void ActiveCall::playBackground(AudioKey audio) {
    if (disconnected_) {
        return;
    }
    background_ = createPlayer(audio, true);
    try {
        connectCurrent();
    } catch (const pj::Error &error) {
        std::cerr << "Warning: SIP call " << getId()
                  << ": cannot play background audio: " << error.info() << std::endl;
    }
}

void ActiveCall::stopBackground() { background_.reset(); }

std::optional<pj::AudioMedia> ActiveCall::activeAudio() {
    const auto info = getInfo();
    for (const auto &media : info.media) {
        if (media.type == PJMEDIA_TYPE_AUDIO && media.status == PJSUA_CALL_MEDIA_ACTIVE) {
            return getAudioMedia(static_cast<int>(media.index));
        }
    }
    return std::nullopt;
}

void ActiveCall::disconnect(SoundPlayer &player) {
    if (player.sink < 0) {
        return;
    }
    // Fails harmlessly if the connection is already gone, e.g. with the call's
    // previous audio stream; PJSIP then logs a warning.
    pjsua_conf_disconnect(player.getPortId(), player.sink);
    player.sink = -1;
}

void ActiveCall::connectCurrent() {
    // The bridge reads no player without a listener, so a disconnected background
    // keeps its position and resumes there.
    if (background_ && announcing()) {
        disconnect(*background_);
    }
    SoundPlayer *const current = announcing() ? announcement_.get() : background_.get();
    if (!current) {
        return;
    }
    const auto sink = activeAudio();
    if (!sink || current->sink == sink->getPortId()) {
        return; // no audio yet or on hold: connected once the audio is active
    }
    disconnect(*current);
    current->startTransmit(*sink);
    current->sink = sink->getPortId();
}

void ActiveCall::reconnect() {
    // PJSIP may replace the call's audio stream, e.g. on hold, which drops every
    // connection to it. Connect again, even to a slot that looks the same.
    if (announcement_) {
        disconnect(*announcement_);
    }
    if (background_) {
        disconnect(*background_);
    }
    connectCurrent();
}

void ActiveCall::processAudioEvents() {
    if (disconnected_) {
        return;
    }
    std::optional<AudioKey> finished;
    if (unplayed_) {
        finished = unplayed_;
        unplayed_.reset();
    } else if (announcement_ && announcement_->completed.load()) {
        // EOF only sets an atomic flag on the media thread. Here, on the main
        // thread, the player may safely be destroyed.
        finished = announcement_->audio;
        announcement_.reset();
        std::cout << "SIP call " << getId() << ": audio playback finished: "
                  << audio_config_.paths.at(*finished).filename().u8string() << std::endl;
    } else {
        return;
    }
    if (auto current_logic = logic_) {
        // The logic may start the next announcement or hang up here.
        current_logic->audioFinished(*finished);
    }
    // Without a next announcement, the background resumes. Connections are
    // tracked, so this does nothing if the logic already connected a sound.
    if (disconnected_) {
        return;
    }
    try {
        connectCurrent();
    } catch (const pj::Error &error) {
        std::cerr << "Warning: SIP call " << getId()
                  << ": cannot resume background audio: " << error.info() << std::endl;
    }
}

void ActiveCall::end(int status_code) {
    ended_ = true;
    if (disconnected_) {
        return;
    }
    try {
        pj::CallOpParam response;
        response.statusCode = static_cast<pjsip_status_code>(status_code);
        hangup(response);
    } catch (const pj::Error &error) {
        std::cerr << "Cannot end SIP call " << getId() << ": " << error.info() << std::endl;
    }
}

void ActiveCall::hangUp() {
    ended_ = true;
    record_.ended();
    setLogic(nullptr);
    end(PJSIP_SC_DECLINE);
}

void ActiveCall::setLogic(std::shared_ptr<Logic> new_logic) {
    if (auto previous_logic = logic_) {
        previous_logic->clientDetach();
    }
    announcement_.reset();
    unplayed_.reset();
    background_.reset();
    logic_ = std::move(new_logic);
    if (auto current_logic = logic_) {
        current_logic->clientAttach(*this);
    }
}

void ActiveCall::accept() {
    pj::CallOpParam response;
    response.statusCode = PJSIP_SC_OK;
    response.opt.audioCount = 1;
    response.opt.videoCount = 0;
    answer(response);
    std::cout << "Accepted SIP call " << getId() << std::endl;
}

void ActiveCall::onCallState(pj::OnCallStateParam &) {
    try {
        const auto info = getInfo();
        std::cout << "SIP call " << getId() << ": " << info.stateText << std::endl;
        if (info.state == PJSIP_INV_STATE_DISCONNECTED) {
            // The account removes this object after the callback has returned.
            disconnected_ = true;
            record_.ended();
        }
    } catch (const pj::Error &error) {
        std::cerr << "Cannot read call state: " << error.info() << std::endl;
    }
}

void ActiveCall::onCallMediaState(pj::OnCallMediaStateParam &) {
    try {
        const auto info = getInfo();
        bool held = false;
        for (const auto &media : info.media) {
            if (media.type == PJMEDIA_TYPE_AUDIO && media.status == PJSUA_CALL_MEDIA_REMOTE_HOLD)
                held = true;
        }
        if (held != on_hold_) {
            on_hold_ = held;
            std::cout << "SIP call " << getId() << (held ? ": on hold" : ": resumed") << std::endl;
        }
        reconnect();
    } catch (const pj::Error &error) {
        std::cerr << "Cannot play call audio: " << error.info() << std::endl;
        // A caller without working audio cannot take part.
        record_.failed();
        end(PJSIP_SC_INTERNAL_SERVER_ERROR);
    }
}

void ActiveCall::onDtmfEvent(pj::OnDtmfEventParam &parameter) {
    if (!(parameter.flags & PJMEDIA_STREAM_DTMF_IS_UPDATE)) {
        std::cout << "SIP call " << getId() << ": key " << parameter.digit << " pressed"
                  << std::endl;
        if (auto current_logic = logic_; current_logic && !parameter.digit.empty()) {
            current_logic->keyPressed(parameter.digit.front());
        }
    }
}

} // namespace eventgamer
