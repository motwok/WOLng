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

rem Builds the Windows coverage preset, runs all tests under OpenCppCoverage and writes build\coverage-windows.xml.
setlocal
cd /d "%~dp0.."
call tools\win-env.cmd cmake --preset windows-x64-coverage >nul || exit /b 1
call tools\win-env.cmd cmake --build --preset windows-x64-coverage || exit /b 1
set "OCC=%ProgramFiles%\OpenCppCoverage\OpenCppCoverage.exe"
set "BIN=build\windows-x64-coverage"
call tools\win-env.cmd "%OCC%" --quiet --sources "%CD%\src" --export_type "cobertura:build\coverage-windows.xml" ^
  --cover_children --working_dir "%CD%" -- ctest --test-dir "%BIN%" --output-on-failure || exit /b 1
echo wrote build\coverage-windows.xml
