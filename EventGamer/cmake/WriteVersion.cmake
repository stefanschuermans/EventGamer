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

# Runs on every build and writes OUTPUT only if the version has changed, so a new
# commit recompiles just the files that include it. Expects VERSION and SOURCE_DIR.
execute_process(
    COMMAND git describe --tags --always --dirty
    WORKING_DIRECTORY "${SOURCE_DIR}"
    OUTPUT_VARIABLE commit
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE result
)
if(NOT result EQUAL 0 OR NOT commit)
    set(commit "unknown commit") # no Git, or not built from a checkout
endif()
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT [=[
#pragma once

namespace eventgamer {

constexpr char version[] = "@VERSION@ (@commit@)";

} // namespace eventgamer
]=] @ONLY)
