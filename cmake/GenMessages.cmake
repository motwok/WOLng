# Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published
# by the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# SPDX-License-Identifier: AGPL-3.0-or-later

# Generates the compiled-in en-US catalog (C++ initializer list) from l10n/en-US.po.
# Usage: cmake -DPO=<file> -DOUT=<file> -P GenMessages.cmake
file(STRINGS "${PO}" lines ENCODING UTF-8)
set(out "// Generated from en-US.po; do not edit.\n")
set(id "")
foreach(line IN LISTS lines)
  if(line MATCHES "^msgid \"(.*)\"$")
    set(id "${CMAKE_MATCH_1}")
  elseif(line MATCHES "^msgstr \"(.*)\"$")
    set(text "${CMAKE_MATCH_1}")
    if(NOT id STREQUAL "")
      string(REGEX MATCH "[^\t -~]" non_ascii "${text}")
      if(non_ascii)
        message(FATAL_ERROR "Non-ASCII text in en-US catalog: ${id}")
      endif()
      string(APPEND out "{\"${id}\", \"${text}\"},\n")
    endif()
    set(id "")
  endif()
endforeach()
if(EXISTS "${OUT}")
  file(READ "${OUT}" old)
else()
  set(old "")
endif()
if(NOT old STREQUAL out)
  file(WRITE "${OUT}" "${out}")
endif()
