#!/usr/bin/env python3

# EventGamer - telephone controls for Snake in MadMapper.
# Copyright (C) 2026 Stefan Schuermans
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.
#
# SPDX-License-Identifier: GPL-3.0-or-later

"""Tells a running EventGamer which game is on, as MadMapper does by OSC.

Useful for tests, and if the switch in MadMapper does not work.
"""

import argparse
import socket
import sys


def osc_string(text):
    """Ends with a zero byte and is filled up to a multiple of four bytes."""
    data = text.encode("ascii") + b"\0"
    return data + b"\0" * (-len(data) % 4)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game", choices=("snake", "pong", "none"))
    parser.add_argument("--host", default="127.0.0.1",
                        help="osc.bind_host of EventGamer (default: %(default)s)")
    parser.add_argument("--port", type=int, default=9001,
                        help="osc.bind_port of EventGamer (default: %(default)s)")
    arguments = parser.parse_args()
    message = osc_string("/eventgamer/play") + osc_string(",s") + osc_string(arguments.game)
    try:
        family, kind, protocol, _, address = socket.getaddrinfo(
            arguments.host, arguments.port, type=socket.SOCK_DGRAM)[0]
        with socket.socket(family, kind, protocol) as udp:
            udp.sendto(message, address)
    except (OSError, OverflowError) as error:
        sys.exit(f"Cannot send: {error}")
    # UDP does not tell whether anybody received it.
    print(f"Sent {arguments.game} to {arguments.host}:{arguments.port}. "
          "EventGamer prints the switch if it was running.")


if __name__ == "__main__":
    main()
