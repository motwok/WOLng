<h1>WOLng
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/icon-dark.svg">
    <img src="assets/icon-light.svg" alt="" height="64" align="right">
  </picture>
  <br clear="right">
</h1>

[![Release](https://img.shields.io/github/v/release/motwok/WOLng)](https://github.com/motwok/WOLng/releases/latest)
![Platforms: windows, linux, macos (Apple Silicon)](https://img.shields.io/badge/platforms-windows%20%7C%20linux%20%7C%20macos%20(Apple%20Silicon)-blue)
[![License](https://img.shields.io/github/license/motwok/WOLng)](LICENSE)
[![Support me on Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20Me-ff5e5b?logo=ko-fi&logoColor=white)](https://ko-fi.com/motwok)

Wake-on-LAN for virtual machines and hosts, with more than just "wake": start, shut down, stop, reset,
restart and update, protected by a time-based one-time password that also covers the action.

> **Status:** in development (0.x).

## Programs

| Program | Runs on | What it does |
|---|---|---|
| `wolng` | Windows, Linux, macOS | Sends a packet with an action and a one-time password |
| `wolngd` | Windows, Linux, macOS | Service built from modules: shuts down or restarts its host (`host`), forwards packets into other networks (`relay`), controls Docker containers and Compose stacks (`docker-container`, `docker-compose`) and stacks in Portainer (`docker-portainer`), Hyper-V VMs on Windows (`hyperv`), libvirt VMs on Linux (`libvirt`) and whatever your own command profiles control |

## How it works

```mermaid
flowchart LR
  S[wolng] -->|UDP, magic packet + 6-byte password| R[wolngd as relay]
  S --> H[wolngd]
  R --> H
  H -->|start, shut down, stop, reset, restart, update| V[VMs, containers, stacks]
  H -->|shut down, restart| O[host]
```

- The packet is a standard magic packet (102 bytes) or a magic packet with a 6-byte SecureOn password
  (108 bytes): a 3-byte key ID and a 6-digit code.
- The code is a TOTP (RFC 6238, HMAC-SHA1, 30 s) whose counter also carries the action, so a captured
  "start" cannot be turned into "stop". For "start" it is the plain TOTP an authenticator app shows.
- Each packet with a password is accepted only once; a captured one cannot be replayed to the same target.
- Containers and Compose stacks can also be updated: pull the newest images and recreate.
- Starting without a password can be allowed per target; every other action always needs a valid code.
- Shutdown and restart wait a configurable time; the operating system announces it, and a valid start
  packet cancels it.

## Documentation

- [Install.md](docs/Install.md): packages for Windows, Linux and macOS, first setup, firewall,
  Gatekeeper.
- [Configuration.md](docs/Configuration.md): commands, targets and grants, modules and priorities, every
  configuration key, relay, log events.
- [Platforms.md](docs/Platforms.md): Hyper-V, libvirt, Docker containers, Compose and Portainer stacks
  (labels), your own profiles.
- [Sender.md](docs/Sender.md): sending, keys, codes from an authenticator app.

## Support Me

If WOLng helps you, you can support it: [Buy Me a Coffee](https://ko-fi.com/motwok)

## License

[GNU AGPL v3 or later](LICENSE). See [NOTICE](NOTICE).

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
