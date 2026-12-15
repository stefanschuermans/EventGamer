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

void ActiveCall::playAudio(AudioKey audio) { startPlayer(audio, false); }

void ActiveCall::playAudioLoop(AudioKey audio) { startPlayer(audio, true); }

void ActiveCall::startPlayer(AudioKey audio, bool loop) {
    if (disconnected_) {
        return;
    }
    try {
        const auto path = audio_config_.paths.find(audio);
        if (path == audio_config_.paths.end()) {
            return; // optional sound that is not configured
        }
        auto next = std::make_unique<SoundPlayer>(audio, loop);
        next->createPlayer(path->second.u8string(), loop ? 0 : PJMEDIA_FILE_NO_LOOP);

        const auto info = getInfo();
        for (const auto &media : info.media) {
            if (media.type == PJMEDIA_TYPE_AUDIO && media.status == PJSUA_CALL_MEDIA_ACTIVE) {
                auto sink = getAudioMedia(static_cast<int>(media.index));
                if (player_) {
                    player_->stopTransmit(sink);
                }
                next->startTransmit(sink);
                break;
            }
        }
        // If media is not active yet, onCallMediaState will connect this player later.
        player_ = std::move(next);

        // Starting audio worked, leave here.
        return;

    } catch (const pj::Error &error) {
        std::cerr << "Warning: SIP call " << getId() << ": cannot play audio: " << error.info()
                  << std::endl;
    } catch (const std::exception &error) {
        std::cerr << "Warning: SIP call " << getId() << ": cannot play audio: " << error.what()
                  << std::endl;
    }

    // Starting audio did not work, send the notification already now, so the
    // logic continues as planned, with only the audio missing, but avoiding
    // to wait for end of failed audio forever.
    if (auto current_logic = logic) {
        current_logic->audioFinished(audio);
    }
}

void ActiveCall::processAudioEvents() {
    if (disconnected_ || !player_ || !player_->completed.load() || player_->notified) {
        return;
    }
    player_->notified = true;
    const auto audio = player_->audio;
    std::cout << "SIP call " << getId() << ": audio playback finished: "
              << audio_config_.paths.at(audio).filename().u8string() << std::endl;
    if (auto current_logic = logic) {
        // EOF only sets an atomic flag on the media thread. Here the logic may
        // safely replace/destroy the player or hang up on the main thread.
        current_logic->audioFinished(audio);
    }
}

void ActiveCall::hangUp() {
    record_.ended();
    setLogic(nullptr);
    if (disconnected_) {
        return;
    }
    pj::CallOpParam response;
    response.statusCode = PJSIP_SC_DECLINE;
    hangup(response);
}

void ActiveCall::setLogic(std::shared_ptr<Logic> new_logic) {
    if (auto previous_logic = logic) {
        previous_logic->clientDetach();
    }
    logic = std::move(new_logic);
    if (auto current_logic = logic) {
        current_logic->clientAttach(*this);
    }
}

void ActiveCall::setQueuePosition(unsigned int position) {
    if (auto current_logic = logic) {
        current_logic->setQueuePosition(position);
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
    if (!player_) {
        return;
    }
    try {
        const auto info = getInfo();
        for (const auto &media : info.media) {
            if (media.type == PJMEDIA_TYPE_AUDIO && media.status == PJSUA_CALL_MEDIA_ACTIVE) {
                auto audio = getAudioMedia(static_cast<int>(media.index));
                player_->startTransmit(audio);
                std::cout << "SIP call " << getId() << ": audio playback active" << std::endl;
                break;
            }
        }
    } catch (const pj::Error &error) {
        std::cerr << "Cannot play queue audio: " << error.info() << std::endl;
        // A caller without working queue audio cannot participate yet.
        record_.failed();
        try {
            pj::CallOpParam response;
            response.statusCode = PJSIP_SC_INTERNAL_SERVER_ERROR;
            hangup(response);
        } catch (const pj::Error &hangup_error) {
            std::cerr << "Cannot end call: " << hangup_error.info() << std::endl;
        }
    }
}

void ActiveCall::onDtmfEvent(pj::OnDtmfEventParam &parameter) {
    if (!(parameter.flags & PJMEDIA_STREAM_DTMF_IS_UPDATE)) {
        std::cout << "SIP call " << getId() << ": key " << parameter.digit << " pressed"
                  << std::endl;
        if (auto current_logic = logic; current_logic && !parameter.digit.empty()) {
            current_logic->keyPressed(parameter.digit.front());
        }
    }
}

} // namespace eventgamer
