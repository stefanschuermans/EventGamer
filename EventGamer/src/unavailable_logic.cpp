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

#include "unavailable_logic.h"
#include "timeout_manager.h"

#include <iostream>

namespace eventgamer {

UnavailableLogic::UnavailableLogic(TimeoutManager &timeout_manager, AudioKey announcement)
    : Logic(timeout_manager), announcement_(announcement) {}

UnavailableLogic::~UnavailableLogic() { timeout_manager_.cancelTimeout(*this); }

void UnavailableLogic::clientAttached() {
    std::cout << "telling a caller that the game is not on" << std::endl;
    record().gameUnavailable();
    timeout_manager_.registerTimeout(*this, static_cast<unsigned int>(time_limit.count()));
    playAudio(announcement_);
}

void UnavailableLogic::audioFinished(AudioKey) {
    // Hanging up usually destroys this logic: no member access afterwards.
    hangUp();
}

void UnavailableLogic::timeoutExpired() {
    std::cout << "announcement did not finish" << std::endl;
    hangUp();
}

} // namespace eventgamer
