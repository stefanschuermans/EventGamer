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

#include "config.h"

namespace eventgamer {

class CallRecord;

class Client {
  public:
    virtual ~Client() = default;

    // Both replace the current sound. A sound that is not configured is skipped
    // and leaves the current sound playing.
    // Plays once; Logic::audioFinished() reports the end.
    virtual void playAudio(AudioKey audio) = 0;
    // Repeats until replaced or the call ends; never reported as finished.
    virtual void playAudioLoop(AudioKey audio) = 0;
    virtual void hangUp() = 0;
    // Collects what happens during this call for the call log.
    virtual CallRecord &record() = 0;
};

} // namespace eventgamer
