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

#include "sip.h"
#include "app_log.h"
#include "call.h"
#include "call_log.h"
#include "game_logic.h"
#include "game_protocol.h"
#include "mapper_watch.h"
#include "osc_transport.h"
#include "queue_logic.h"
#include "registration_retry.h"
#include "shutdown.h"
#include "timeout_manager.h"

#include <pjsua2.hpp>

#include <algorithm>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace eventgamer {
namespace {

class SipAccount final : public pj::Account {
  public:
    // Both logs may be null.
    SipAccount(const AudioConfig &audio, const QueueConfig &queue,
               std::shared_ptr<GameLogic> game_logic, TimeoutManager &timeout_manager,
               CallLog *call_log, AppLog *app_log)
        : audio_config_(audio), queue_config_(queue), game_logic_(std::move(game_logic)),
          timeout_manager_(timeout_manager), call_log_(call_log), app_log_(app_log) {}

    ~SipAccount() override {
        // Detach logic while the OSC transport is still alive so the current
        // game receives its stop message, including during exception unwinding.
        for (const auto &call : calls_) {
            call->record().shutDown();
            call->record().ended();
            try {
                call->setLogic(nullptr);
            } catch (const std::exception &error) {
                std::cerr << "Cannot detach call logic during shutdown: " << error.what()
                          << std::endl;
            }
            log_call(*call);
        }
        // Destroy remaining calls while their account and endpoint are alive.
        calls_.clear();
        shutdown();
    }

    void remove_finished_calls() {
        const auto previous_size = calls_.size();
        // Calls the remote side ended (hang-up, dropped call) still have their
        // logic attached. Detach it before the next caller is promoted, so a
        // running game receives its stop message and no logic keeps a pointer
        // to a removed call. Calls we hung up ourselves already have no logic.
        for (const auto &call : calls_) {
            if (call->finished()) {
                try {
                    call->setLogic(nullptr);
                } catch (const std::exception &error) {
                    std::cerr << "Cannot detach logic of ended call: " << error.what() << std::endl;
                }
                log_call(*call);
            }
        }
        calls_.erase(std::remove_if(calls_.begin(), calls_.end(),
                                    [](const auto &call) { return call->finished(); }),
                     calls_.end());
        if (calls_.size() != previous_size) {
            update_queue_positions();
        }
    }

    void onIncomingCall(pj::OnIncomingCallParam &parameter) override {
        std::cout << "Incoming SIP call " << parameter.callId << std::endl;
        try {
            auto call = std::make_unique<ActiveCall>(*this, parameter.callId, audio_config_);
            call->startRecord();
            call->record().queued(static_cast<unsigned int>(calls_.size()));
            call->setLogic(std::make_shared<QueueLogic>(timeout_manager_, queue_config_));
            auto &active = *call;
            // Incoming callbacks and answers run serially on main. Append before
            // answer(), which may itself invoke call callbacks synchronously.
            calls_.push_back(std::move(call));
            update_queue_positions();
            active.accept();
        } catch (const pj::Error &error) {
            std::cerr << "Cannot accept incoming call: " << error.info() << std::endl;
            end_failed_call(parameter.callId);
        } catch (const std::exception &error) {
            std::cerr << "Cannot accept incoming call: " << error.what() << std::endl;
            end_failed_call(parameter.callId);
        }
    }

    void process_audio_events() {
        for (const auto &call : calls_) {
            call->processAudioEvents();
        }
    }

    // Sends a REGISTER when the next attempt is due. PJSIP's own retry is off:
    // it gives up for good on failures it does not consider temporary, such as
    // a 401 after repeated stale nonces while the server or network is unstable.
    void retry_registration_if_due() {
        if (!registration_retry_.due(RegistrationRetry::Clock::now()))
            return;
        try {
            setRegistration(true);
        } catch (const pj::Error &error) {
            const auto delay = registration_retry_.failed(RegistrationRetry::Clock::now());
            std::cerr << "Cannot send SIP registration: " << error.info() << "; retrying in "
                      << delay.count() << " s" << std::endl;
            if (app_log_)
                app_log_->sipOffline(0, error.reason);
        }
    }

    void onRegState(pj::OnRegStateParam &parameter) override {
        try {
            const auto info = getInfo();
            std::cout << "SIP registration: " << parameter.code;
            if (!parameter.reason.empty())
                std::cout << ' ' << parameter.reason;
            std::cout << (info.regIsActive ? " (registered)" : " (not registered)");
            if (parameter.status != PJ_SUCCESS)
                std::cout << ": " << pj::Endpoint::instance().utilStrError(parameter.status);
            // Same failure test as PJSIP; a successful unregistration is none.
            const int code = parameter.code;
            const bool failed = parameter.status != PJ_SUCCESS || code < 0 || code >= 300;
            if (info.regIsActive) {
                registration_retry_.succeeded();
                if (app_log_)
                    app_log_->sipOnline();
            } else if (failed) {
                const auto delay = registration_retry_.failed(RegistrationRetry::Clock::now());
                std::cout << "; retrying in " << delay.count() << " s";
                if (app_log_) {
                    auto reason = parameter.reason;
                    if (reason.empty() && parameter.status != PJ_SUCCESS)
                        reason = pj::Endpoint::instance().utilStrError(parameter.status);
                    app_log_->sipOffline(code > 0 ? static_cast<unsigned int>(code) : 0, reason);
                }
            }
            std::cout << std::endl;
        } catch (const pj::Error &error) {
            std::cerr << "Cannot read SIP registration state: " << error.info() << std::endl;
            // Without the state, retrying is safer than possibly never registering.
            registration_retry_.failed(RegistrationRetry::Clock::now());
        }
    }

  private:
    void log_call(ActiveCall &call) {
        if (call_log_)
            call_log_->write(call.record());
    }

    void update_queue_positions() {
        if (!calls_.empty() && calls_.front()->logic != game_logic_) {
            calls_.front()->setLogic(game_logic_);
        }
        for (std::size_t index = 0; index < calls_.size(); ++index) {
            calls_[index]->setQueuePosition(static_cast<unsigned int>(index));
        }
    }

    void end_failed_call(int call_id) {
        for (const auto &call : calls_) {
            if (call->getId() == call_id && !call->finished()) {
                call->record().failed();
                try {
                    pj::CallOpParam response;
                    response.statusCode = PJSIP_SC_INTERNAL_SERVER_ERROR;
                    call->hangup(response);
                } catch (const pj::Error &error) {
                    std::cerr << "Cannot end failed call: " << error.info() << std::endl;
                }
                break;
            }
        }
    }

    AudioConfig audio_config_;
    QueueConfig queue_config_;
    std::shared_ptr<GameLogic> game_logic_;
    TimeoutManager &timeout_manager_;
    CallLog *call_log_;
    AppLog *app_log_;
    RegistrationRetry registration_retry_;
    // Oldest accepted call first; erase preserves the order of remaining calls.
    std::vector<std::unique_ptr<ActiveCall>> calls_;
};

// Declared before the account so the account is destroyed before the endpoint.
class DiagnosticEndpoint final : public pj::Endpoint {
  public:
    explicit DiagnosticEndpoint(CallLog *call_log) : call_log_(call_log) {}

    void onRejectedIncomingCall(pj::OnRejectedIncomingCallParam &parameter) override {
        std::cerr << "Incoming SIP call rejected by PJSIP: " << parameter.statusCode << " "
                  << parameter.reason << std::endl;
        // Without a free line PJSIP answers busy and onIncomingCall() never runs.
        if (call_log_ && parameter.callId == PJSUA_INVALID_ID) {
            CallRecord record(parse_caller(parameter.remoteInfo));
            record.turnedAway();
            call_log_->write(record);
        }
    }

  private:
    CallLog *call_log_;
};

class SipEndpoint final {
  public:
    DiagnosticEndpoint endpoint;

    explicit SipEndpoint(CallLog *call_log) : endpoint(call_log) { endpoint.libCreate(); }
    ~SipEndpoint() {
        try {
            endpoint.libDestroy();
        } catch (const pj::Error &error) {
            std::cerr << "SIP shutdown error: " << error.info() << std::endl;
        }
    }
    SipEndpoint(const SipEndpoint &) = delete;
    SipEndpoint &operator=(const SipEndpoint &) = delete;
};

void report_mapper_change(MapperWatch::Change change, AppLog *app_log) {
    if (change == MapperWatch::Change::silent) {
        std::cerr << "Warning: MadMapper did not answer the stop message within "
                  << MapperWatch::reply_timeout.count() << " s" << std::endl;
        if (app_log)
            app_log->mapperSilent();
    } else {
        std::cout << "MadMapper responds again" << std::endl;
        if (app_log)
            app_log->mapperResponding();
    }
}

} // namespace

void run_sip(const SipConfig &config, const AudioConfig &audio, const OscConfig &osc,
             const QueueConfig &queue, const std::optional<CallLogConfig> &call_log_config,
             AppLog *app_log, bool sip_trace) {
    // Keep URI construction unambiguous until separate domain/proxy settings exist.
    if (config.server.find_first_of(" \t\r\n@;/<>?#") != std::string::npos ||
        config.server.find("://") != std::string::npos || config.server.rfind("sip:", 0) == 0 ||
        config.server.rfind("sips:", 0) == 0) {
        throw std::runtime_error("sip.server must be a hostname or IP address with optional port, "
                                 "without a SIP URI prefix");
    }
    if (config.username.find_first_of(" \t\r\n@:/;<>?#") != std::string::npos) {
        throw std::runtime_error(
            "sip.username must be a SIP user name without a domain or URI prefix");
    }

    // Declared first, so it outlives the endpoint and account that write to it.
    std::optional<CallLog> call_log;
    if (call_log_config) {
        call_log.emplace(call_log_config->directory);
        std::cout << "Logging calls to " << call_log_config->directory.u8string() << std::endl;
    }
    CallLog *const call_log_pointer = call_log ? &*call_log : nullptr;

    SipEndpoint runtime(call_log_pointer);
    auto &endpoint = runtime.endpoint;
    pj::EpConfig endpoint_config;
    endpoint_config.uaConfig.threadCnt = 0;
    endpoint_config.uaConfig.mainThreadOnly = true;
    endpoint_config.logConfig.level = sip_trace ? 5 : 3;
    endpoint_config.logConfig.consoleLevel = sip_trace ? 4 : 3;
    endpoint_config.logConfig.msgLogging = sip_trace;
    // Silence detection drops quiet audio, such as a soft "s" at the start of a
    // sound, so send all of it.
    endpoint_config.medConfig.noVad = true;
    endpoint.libInit(endpoint_config);
    // The limit is compiled into PJSIP, see build_pjsua2.sh.
    std::cout << "Accepting up to " << endpoint_config.uaConfig.maxCalls
              << " simultaneous calls, including the player." << std::endl;

    pj::TransportConfig transport;
    transport.port = 0; // Let the OS choose an available local SIP port.
    const auto transport_id = endpoint.transportCreate(PJSIP_TRANSPORT_UDP, transport);
    const auto transport_info = endpoint.transportGetInfo(transport_id);
    std::cout << "SIP UDP listening on " << transport_info.localAddress << "; advertised address "
              << transport_info.localName << std::endl;
    endpoint.libStart();
    endpoint.audDevManager().setNullDev();
    // Open every sound once, so a missing or unsupported file stops startup
    // instead of ending the program when it is first played during a call.
    // Uses the C API: pj::AudioMediaPlayer's destructor removes its conference
    // port twice, which logs a harmless "Remove port ... failed" per file.
    for (const auto &[key, path] : audio.paths) {
        const auto file = path.u8string();
        pj_str_t name = pj_str(const_cast<char *>(file.c_str()));
        pjsua_player_id player;
        const pj_status_t status = pjsua_player_create(&name, PJMEDIA_FILE_NO_LOOP, &player);
        if (status != PJ_SUCCESS) {
            throw std::runtime_error("Cannot open audio file " + file + ": " +
                                     endpoint.utilStrError(status));
        }
        pjsua_player_destroy(player);
    }

    OSCTransport osc_transport(osc);
    GameProtocol game_protocol(osc_transport);
    TimeoutManager timeout_manager;
    MapperWatch mapper_watch;
    auto game_logic = std::make_shared<GameLogic>(game_protocol, timeout_manager, mapper_watch);
    SipAccount account(audio, queue, game_logic, timeout_manager, call_log_pointer, app_log);
    pj::AccountConfig account_config;
    account_config.idUri = "sip:" + config.username + "@" + config.server;
    account_config.regConfig.registrarUri = "sip:" + config.server;
    // The main loop sends the first REGISTER and every retry, see
    // retry_registration_if_due(); PJSIP only refreshes a registration.
    account_config.regConfig.registerOnAdd = false;
    account_config.regConfig.retryIntervalSec = 0;
    account_config.regConfig.unregWaitMsec = 2000;
    account_config.sipConfig.authCreds.emplace_back("digest", "*", config.username, 0,
                                                    config.password);
    if (shutdown_requested()) {
        return;
    }
    account.create(account_config);
    std::cout << "SIP started; waiting for registration and shutdown events." << std::endl;
    if (app_log)
        app_log->started(endpoint_config.uaConfig.maxCalls);

    while (!shutdown_requested()) {
        const int result = endpoint.libHandleEvents(10);
        game_protocol.poll();
        timeout_manager.tick();
        account.retry_registration_if_due();
        account.remove_finished_calls();
        account.process_audio_events();
        if (const auto change = mapper_watch.poll())
            report_mapper_change(*change, app_log);
        if (app_log)
            app_log->poll();
        if (result < 0 && !shutdown_requested()) {
            throw std::runtime_error("SIP event processing failed: " + std::to_string(result));
        }
    }
    std::cout << "Shutting down SIP." << std::endl;
    // Log this first: unregistering can take seconds, and whoever stops EventGamer
    // may lose patience and kill it, which is no crash.
    if (app_log)
        app_log->stopped(shutdown_reason());
    // Account destruction initiates unregistration; libDestroy waits for it.
}

} // namespace eventgamer
