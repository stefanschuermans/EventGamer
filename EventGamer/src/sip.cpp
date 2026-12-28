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
#include "game_switch.h"
#include "mapper_watch.h"
#include "osc_transport.h"
#include "pong_match.h"
#include "queue_logic.h"
#include "registration_retry.h"
#include "shutdown.h"
#include "timeout_manager.h"
#include "unavailable_logic.h"

#include <pjsua2.hpp>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace eventgamer {
namespace {

// The phone number of one game, with its own registration, calls and queue.
class SipAccount final : public pj::Account {
  public:
    // server is only used in messages. Both logs may be null.
    SipAccount(std::string server, const GameConfig &game, const QueueConfig &queue,
               CallQueue::Seats seats, TimeoutManager &timeout_manager, CallLog *call_log,
               AppLog *app_log)
        : server_(std::move(server)), game_(game.id), audio_config_(game.audio),
          timeout_manager_(timeout_manager),
          queue_(std::move(seats),
                 [&timeout_manager, queue](bool returning) {
                     return std::make_shared<QueueLogic>(timeout_manager, queue, returning);
                 }),
          call_log_(call_log), app_log_(app_log) {}

    ~SipAccount() override {
        queue_.clear();
        // Detach logic while the OSC transport is still alive so the current
        // game receives its stop message, including during exception unwinding.
        // Complete every record first: a player leaving ends the match of another.
        for (const auto &call : calls_) {
            call->record().shutDown();
            call->record().ended();
        }
        for (const auto &call : calls_) {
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

    // Tells the account which game is on. If it is not this one, the running game
    // ends, and every caller, also of later calls, hears why and is hung up.
    void switch_to(const std::optional<GameId> &game_on) {
        if (game_on == game_) {
            closed_.reset();
            return;
        }
        closed_ = game_on ? AudioKey::unavailable : AudioKey::no_game;
        // Complete every record first, as in the destructor.
        for (const auto &call : calls_)
            call->record().gameUnavailable();
        queue_.dismiss([this]() { return make_unavailable_logic(); });
    }

    // Runs on every pass of the main loop. The queue drops a call as soon as it
    // ends and lets the next caller play; the call itself stays until the phone
    // confirms the end, and is then logged and destroyed.
    void update_calls() {
        queue_.update();
        for (const auto &call : calls_) {
            if (call->finished()) {
                // Already out of the queue, which detached its logic; this only
                // makes sure no pointer to a removed call remains.
                queue_.remove(*call);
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
    }

    void onIncomingCall(pj::OnIncomingCallParam &parameter) override {
        std::cout << "Incoming SIP call " << parameter.callId << " for " << name_of(game_)
                  << std::endl;
        try {
            auto call = std::make_unique<ActiveCall>(*this, parameter.callId, audio_config_);
            call->startRecord();
            call->record().setCalled(game_);
            auto &active = *call;
            // Incoming callbacks and answers run serially on main. Queue before
            // answer(), which may itself invoke call callbacks synchronously.
            calls_.push_back(std::move(call));
            if (closed_)
                active.setLogic(make_unavailable_logic());
            else
                queue_.add(active);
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
            // Usually PJSIP has already reported this failure to onRegState(),
            // which scheduled the next attempt.
            if (!registration_retry_.scheduled())
                registration_failed(0, error.reason, error.status);
        }
    }

    void onRegState(pj::OnRegStateParam &parameter) override {
        try {
            const auto info = getInfo();
            // Same failure test as PJSIP; a successful unregistration is none.
            const int code = parameter.code;
            const bool failed = parameter.status != PJ_SUCCESS || code < 0 || code >= 300;
            if (failed && !info.regIsActive) {
                registration_failed(code > 0 ? static_cast<unsigned int>(code) : 0,
                                    parameter.reason, parameter.status);
                return;
            }
            std::cout << "SIP registration for " << name_of(game_) << ": " << parameter.code;
            if (!parameter.reason.empty())
                std::cout << ' ' << parameter.reason;
            std::cout << (info.regIsActive ? " (registered)" : " (not registered)");
            if (parameter.status != PJ_SUCCESS)
                std::cout << ": " << pj::Endpoint::instance().utilStrError(parameter.status);
            std::cout << std::endl;
            if (info.regIsActive) {
                registration_retry_.succeeded();
                if (app_log_)
                    app_log_->sipOnline(game_);
            }
        } catch (const pj::Error &error) {
            std::cerr << "Cannot read SIP registration state: " << error.info() << std::endl;
            // Without the state, retrying is safer than possibly never registering.
            registration_retry_.failed(RegistrationRetry::Clock::now());
        }
    }

  private:
    // Schedules the next attempt and reports the failure. code is the SIP
    // status, or 0 if there is none; status is PJSIP's own error, if any.
    void registration_failed(unsigned int code, std::string reason, pj_status_t status) {
        const auto delay = registration_retry_.failed(RegistrationRetry::Clock::now());
        auto &endpoint = pj::Endpoint::instance();
        std::string error;
        if (status != PJ_SUCCESS)
            error = endpoint.utilStrError(status);
        // If the server's name cannot be resolved, PJSIP reports a 502 that no
        // server sent, with only the text of its own error to tell them apart.
        if (status == PJ_ERESOLVE || reason == endpoint.utilStrError(PJ_ERESOLVE)) {
            code = 0;
            reason = "cannot resolve \"" + server_ +
                     "\"; check the internet connection, DNS and sip.server";
            error.clear();
        } else if (reason.empty()) {
            reason = error;
        }
        std::cerr << "SIP registration for " << name_of(game_) << " failed: ";
        if (code != 0)
            std::cerr << code << ' ';
        std::cerr << reason;
        if (!error.empty() && error != reason)
            std::cerr << ": " << error;
        std::cerr << ". Retrying in " << delay.count() << " s" << std::endl;
        if (app_log_)
            app_log_->sipOffline(game_, code, reason);
    }

    std::shared_ptr<Logic> make_unavailable_logic() const {
        return std::make_shared<UnavailableLogic>(timeout_manager_, *closed_);
    }

    void log_call(ActiveCall &call) {
        if (call_log_)
            call_log_->write(call.record());
    }

    void end_failed_call(int call_id) {
        for (const auto &call : calls_) {
            if (call->getId() == call_id && !call->finished()) {
                call->record().failed();
                call->end(PJSIP_SC_INTERNAL_SERVER_ERROR);
                break;
            }
        }
    }

    std::string server_;
    const GameId game_;
    AudioConfig audio_config_;
    TimeoutManager &timeout_manager_;
    // Set while this game is not on: what callers hear instead.
    std::optional<AudioKey> closed_;
    CallQueue queue_;
    CallLog *call_log_;
    AppLog *app_log_;
    RegistrationRetry registration_retry_;
    // Every connected call, oldest first, including calls that already left the
    // queue: PJSIP needs each call object until the phone confirms the end.
    std::vector<std::unique_ptr<ActiveCall>> calls_;
};

// Declared before the accounts so they are destroyed before the endpoint.
class DiagnosticEndpoint final : public pj::Endpoint {
  public:
    DiagnosticEndpoint(CallLog *call_log, const std::vector<GameConfig> &games)
        : call_log_(call_log) {
        for (const auto &game : games)
            numbers_.emplace(game.username, game.id);
    }

    void onRejectedIncomingCall(pj::OnRejectedIncomingCallParam &parameter) override {
        std::cerr << "Incoming SIP call rejected by PJSIP: " << parameter.statusCode << " "
                  << parameter.reason << std::endl;
        // Without a free line PJSIP answers busy and onIncomingCall() never runs.
        if (call_log_ && parameter.callId == PJSUA_INVALID_ID) {
            CallRecord record(parse_caller(parameter.remoteInfo));
            const auto called = numbers_.find(parse_caller(parameter.localInfo).number);
            if (called != numbers_.end())
                record.setCalled(called->second);
            record.turnedAway();
            call_log_->write(record);
        }
    }

  private:
    CallLog *call_log_;
    std::map<std::string, GameId> numbers_;
};

class SipEndpoint final {
  public:
    DiagnosticEndpoint endpoint;

    SipEndpoint(CallLog *call_log, const std::vector<GameConfig> &games)
        : endpoint(call_log, games) {
        endpoint.libCreate();
    }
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

CallQueue::Seats make_seats(const GameConfig &game, GameProtocol &protocol,
                            TimeoutManager &timeout_manager, MapperWatch &mapper_watch) {
    if (game.id == GameId::pong) {
        const auto match = std::make_shared<PongMatch>(protocol, timeout_manager, mapper_watch,
                                                       game.no_input_timeout_seconds);
        return {PongMatch::seats(match), [match]() { return match->open(); },
                [match]() { match->settle(); }};
    }
    const auto snake = std::make_shared<GameLogic>(protocol, timeout_manager, mapper_watch,
                                                   game.no_input_timeout_seconds);
    return {{snake}, []() { return true; }, [snake]() { snake->settle(); }};
}

pj::AccountConfig make_account_config(const std::string &server, const GameConfig &game) {
    pj::AccountConfig account_config;
    account_config.idUri = "sip:" + game.username + "@" + server;
    account_config.regConfig.registrarUri = "sip:" + server;
    // The main loop sends the first REGISTER and every retry, see
    // retry_registration_if_due(); PJSIP only refreshes a registration.
    account_config.regConfig.registerOnAdd = false;
    account_config.regConfig.retryIntervalSec = 0;
    account_config.regConfig.unregWaitMsec = 2000;
    account_config.sipConfig.authCreds.emplace_back("digest", "*", game.username, 0, game.password);
    return account_config;
}

} // namespace

void run_sip(const Config &config, AppLog *app_log, bool sip_trace) {
    // Keep URI construction unambiguous until separate domain/proxy settings exist.
    const auto &server = config.sip.server;
    if (server.find_first_of(" \t\r\n@;/<>?#") != std::string::npos ||
        server.find("://") != std::string::npos || server.rfind("sip:", 0) == 0 ||
        server.rfind("sips:", 0) == 0) {
        throw std::runtime_error("sip.server must be a hostname or IP address with optional port, "
                                 "without a SIP URI prefix");
    }
    for (const auto &game : config.games) {
        if (game.username.find_first_of(" \t\r\n@:/;<>?#") != std::string::npos) {
            throw std::runtime_error(std::string{name_of(game.id)} +
                                     ".username must be a SIP user name without a domain or URI "
                                     "prefix");
        }
    }

    // Declared first, so it outlives the endpoint and accounts that write to it.
    std::optional<CallLog> call_log;
    if (config.call_log) {
        call_log.emplace(config.call_log->directory);
        std::cout << "Logging calls to " << config.call_log->directory.u8string() << std::endl;
    }
    CallLog *const call_log_pointer = call_log ? &*call_log : nullptr;

    SipEndpoint runtime(call_log_pointer, config.games);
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
              << " simultaneous calls, including the players." << std::endl;
    for (const auto &game : config.games) {
        if (game.no_input_timeout_seconds == 0) {
            std::cerr << "Warning: the no-input timeout of " << name_of(game.id)
                      << " is off; a player who stops pressing keys keeps the game until they "
                         "hang up."
                      << std::endl;
        }
    }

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
    std::set<std::filesystem::path> sounds;
    for (const auto &game : config.games) {
        for (const auto &[key, path] : game.audio.paths)
            sounds.insert(path);
    }
    for (const auto &path : sounds) {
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

    OSCTransport osc_transport(config.osc);
    GameProtocol game_protocol(osc_transport);
    TimeoutManager timeout_manager;
    MapperWatch mapper_watch;
    std::vector<GameId> games;
    for (const auto &game : config.games)
        games.push_back(game.id);
    GameSwitch game_switch(games, config.start);
    // Every account is destroyed before the objects above.
    std::vector<std::unique_ptr<SipAccount>> accounts;
    for (const auto &game : config.games) {
        accounts.push_back(std::make_unique<SipAccount>(
            server, game, config.queue,
            make_seats(game, game_protocol, timeout_manager, mapper_watch), timeout_manager,
            call_log_pointer, app_log));
        accounts.back()->switch_to(game_switch.game());
    }
    if (shutdown_requested()) {
        return;
    }
    // PJSIP finds the account of an incoming call by the number that was called.
    for (std::size_t index = 0; index < accounts.size(); ++index) {
        const auto &game = config.games[index];
        accounts[index]->create(make_account_config(server, game));
        std::cout << "The number for " << name_of(game.id) << " is " << game.username << std::endl;
    }
    std::cout << "SIP started; waiting for registration and shutdown events." << std::endl;
    std::cout << "Game that is on: " << name_of(game_switch.game()) << std::endl;
    if (app_log) {
        app_log->started(endpoint_config.uaConfig.maxCalls);
        app_log->switchedTo(game_switch.game());
    }
    game_protocol.setHandler(GameSwitch::address, [&](const OSCMessage &message) {
        if (!game_switch.receive(message))
            return;
        std::cout << "Switching to: " << name_of(game_switch.game()) << std::endl;
        for (const auto &account : accounts)
            account->switch_to(game_switch.game());
        // Its scene is gone, so the previous game may not answer the stop.
        mapper_watch.stopWaiting();
        if (app_log)
            app_log->switchedTo(game_switch.game());
    });

    while (!shutdown_requested()) {
        const int result = endpoint.libHandleEvents(10);
        game_protocol.poll();
        timeout_manager.tick();
        for (const auto &account : accounts) {
            account->retry_registration_if_due();
            account->update_calls();
            account->process_audio_events();
        }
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
    // Destroying the accounts initiates unregistration; libDestroy waits for it.
}

} // namespace eventgamer
