@echo off
rem Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de
rem
rem This program is free software: you can redistribute it and/or modify
rem it under the terms of the GNU Affero General Public License as published
rem by the Free Software Foundation, either version 3 of the License, or
rem (at your option) any later version.
rem
rem This program is distributed in the hope that it will be useful,
rem but WITHOUT ANY WARRANTY; without even the implied warranty of
rem MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
rem GNU Affero General Public License for more details.
rem
rem You should have received a copy of the GNU Affero General Public License
rem along with this program.  If not, see <https://www.gnu.org/licenses/>.
rem
rem SPDX-License-Identifier: AGPL-3.0-or-later

rem Local gate: Windows and Linux (container) coverage, merged.
setlocal
cd /d "%~dp0.."
call tools\coverage-windows.cmd >build\coverage-windows.log 2>&1 || (type build\coverage-windows.log & exit /b 1)
docker run --rm -v "%CD%:/src" -v wolng-vcpkg-cache:/root/.cache/vcpkg wolng-linux-build sh tools/coverage-posix.sh >build\coverage-linux.log 2>&1 || (type build\coverage-linux.log & exit /b 1)
docker run --rm -v "%CD%:/src" wolng-linux-build python3 tools/coverage_merge.py --not-measured src/platform/macos/ --out build/coverage-merged.xml build/coverage-linux.xml build/coverage-windows.xml
