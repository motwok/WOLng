# Contributing to WOLng

Thanks for your interest in WOLng!

This project follows a [Code of Conduct](CODE_OF_CONDUCT.md); please be respectful.

> **Security issue?** Do **not** open a public issue; report it privately, see [SECURITY.md](SECURITY.md).

## Ways to contribute

- **Bug reports**: [open an issue](https://github.com/motwok/WOLng/issues)
- **Feature requests**: [open an issue](https://github.com/motwok/WOLng/issues)
- **Pull requests** are welcome, see below.

Ideas, reproductions and well-described problems are genuinely valuable too.

## Pull requests

The WOLng services run as LocalSystem or root and can shut down computers and virtual machines, so every
change is reviewed carefully before it is merged. To make that easy:

- For anything larger than a small fix, open an issue first so the approach can be agreed on.
- Keep a pull request focused on one change. Work on a branch of your fork and target `master`.
- Use a Conventional Commit style title, for example `feat: ...`, `fix: ...`, `docs: ...`.
- Write code, comments and documentation in English. C++20, the C++ standard library and operating system
  APIs; new dependencies need to be agreed in an issue first. No own cryptography.
- Do not put raw non-ASCII characters into source code; write them as escape sequences (`\uXXXX`).
  Translation catalogs are the exception.
- New or changed messages need both translations, en-US and de-DE.
- Diagrams in Markdown are Mermaid, not ASCII art.
- The build, including all tests and the smoke test, must be green and `clang-format` clean.
- Test coverage (all platforms combined) must stay at 100%; add tests with new code.
- A change to `src/` also needs a run in the maintainer's test VM with Hyper-V (check "VM test is current");
  the maintainer does that run and commits its result in `tests/coverage-data`.

By submitting a pull request you agree that your contribution is licensed under the
**GNU AGPL v3** (see [LICENSE](LICENSE)).

## Writing a good bug report

Please include:

- **What happened** and **what you expected**.
- The **program** and its **version** (`<program> version`).
- The **operating system** and **architecture**; for libvirt targets the libvirt version, for Docker targets `docker version`.
- The relevant **log lines** and the **configuration** (`<program> config show`). Logs never contain keys
  or codes; never post a key.
- **Steps to reproduce**, if you can; even rough ones help.

Remove host names, addresses or MAC addresses you do not want to make public before posting.

## Feature requests

Describe the problem you're trying to solve, not just a proposed solution; it helps find the best fit.
Note that not every request will be implemented; WOLng intentionally stays small and focused.

## Forking

WOLng is licensed under the **GNU AGPL v3** (see [LICENSE](LICENSE)). You are of course free to fork
and modify it under those terms.

## Support Me

If WOLng helps you, you can support it: [Buy Me a Coffee](https://ko-fi.com/motwok)

---

Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published
by the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.

SPDX-License-Identifier: AGPL-3.0-or-later
