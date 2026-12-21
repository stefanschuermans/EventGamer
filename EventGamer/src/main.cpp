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

#include "app_log.h"
#include "config.h"
#include "shutdown.h"
#include "sip.h"
#include "version.h"

#include <pjsua2.hpp>
#include <toml++/toml.hpp>

#include <exception>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace {

// Prints an error that ends EventGamer, and logs it if the log is already open.
void report_error(const std::string &message, std::optional<eventgamer::AppLog> &app_log) {
    std::cerr << message << '\n';
    if (app_log)
        app_log->failed(message);
}

} // namespace

int main(int argc, char *argv[]) {
    if (argc == 2 && std::string_view{argv[1]} == "--help") {
        std::cout << "Usage: EventGamer <config.toml> [--sip-trace]\n";
        return 0;
    }
    if ((argc != 2 && argc != 3) || (argc == 3 && std::string_view{argv[2]} != "--sip-trace")) {
        std::cerr << "Usage: EventGamer <config.toml> [--sip-trace]\n";
        return 1;
    }
    std::optional<eventgamer::AppLog> app_log;
    try {
        eventgamer::install_shutdown_handlers();
        const auto config_file = std::filesystem::u8path(argv[1]);
        const auto config = eventgamer::load_config(config_file);
        std::cout << "Configuration loaded successfully.\n";
        if (config.call_log) {
            app_log.emplace(config.call_log->directory, eventgamer::version,
                            config_file.filename().u8string());
        }
        eventgamer::run_sip(config.sip, config.audio, config.osc, config.queue, config.game,
                            config.call_log, app_log ? &*app_log : nullptr, argc == 3);
        return 0;
    } catch (const toml::parse_error &error) {
        std::cerr << "Configuration parse error: " << error << '\n';
    } catch (const pj::Error &error) {
        report_error("SIP error: " + error.info(), app_log);
    } catch (const std::exception &error) {
        report_error(std::string{"EventGamer error: "} + error.what(), app_log);
    }
    return 1;
}
