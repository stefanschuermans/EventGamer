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

#include "call_record.h"
#include "client.h"
#include "timeout_manager.h"

namespace eventgamer {

class Logic {
  public:
    Logic(TimeoutManager &timeout_manager);
    virtual ~Logic() = default;

    void clientAttach(Client &client);
    void clientDetach();

    virtual void keyPressed(char key) = 0;
    virtual void clientAttached() = 0;
    virtual void clientDetaching() = 0;
    virtual void audioFinished(AudioKey audio) = 0;
    virtual void setQueuePosition(unsigned int position) = 0;
    virtual void timeoutExpired() = 0;

  protected:
    void hangUp();
    void playAudio(AudioKey audio);
    void playBackground(AudioKey audio);
    void stopBackground();
    // Record of the attached call, or one that nobody reads without a client.
    CallRecord &record();

    TimeoutManager &timeout_manager_;
    Client *client_;

  private:
    CallRecord unused_record_;
};

} // namespace eventgamer
