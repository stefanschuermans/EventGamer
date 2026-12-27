#!/usr/bin/env bash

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

# Speaks a text with every English voice of macOS, to pick one for the recordings.

set -euo pipefail

if [[ $# -eq 0 || $1 == --help ]]; then
    echo "Usage: try_voices.sh TEXT, e.g. try_voices.sh 13"
    echo "Prints the name of each voice before it speaks. Ctrl+C stops."
    exit
fi

trap 'exit 130' INT

# A line of the list is "Name (Language)   en_US   # sample". Some voices are listed twice.
say -v '?' | sed -nE 's/^(.*[^ ]) +en[_-][^ ]+ +#.*$/\1/p' | awk '!seen[$0]++' |
    while IFS= read -r voice; do
        echo "$voice"
        say -v "$voice" -- "$*" </dev/null
        sleep 0.3
    done
