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

    // A call has two layers of sound: announcements over background music.
    // Plays an announcement once, replacing the current one without reporting it.
    // The background pauses meanwhile. Logic::audioFinished() reports the end on a
    // later main-loop pass, never from inside this call, also for a sound that is not
    // configured or cannot be played, so a sequence of sounds skips it.
    virtual void playAudio(AudioKey audio) = 0;
    // Repeats a sound behind the announcements until stopped or replaced; never
    // reported as finished. It pauses during announcements and resumes where it
    // stopped. A sound that is not configured leaves the background silent.
    virtual void playBackground(AudioKey audio) = 0;
    virtual void stopBackground() = 0;
    virtual void hangUp() = 0;
    // Collects what happens during this call for the call log.
    virtual CallRecord &record() = 0;
};

} // namespace eventgamer
