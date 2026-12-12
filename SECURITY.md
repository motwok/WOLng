# Security Policy

The WOLng service runs as LocalSystem or root, accept packets from the network and can start, shut down
and restart virtual machines and computers. That makes it security-sensitive by nature, and reports are
taken seriously.

## Reporting a vulnerability

**Please report vulnerabilities privately; do not open a public issue, pull request, or discussion for a
security problem.**

Use **GitHub's private vulnerability reporting**:

1. Go to the repository's **Security** tab ->
   **[Report a vulnerability](https://github.com/motwok/WOLng/security/advisories/new)**.
2. Describe the issue with enough detail to reproduce and assess it.

This keeps the report private between you and the maintainer and integrates with GitHub Security
Advisories for a coordinated fix and disclosure.

### What to include

- A clear description of the vulnerability and its **impact**.
- **Steps to reproduce** (or a proof of concept).
- Affected **program and version** and your **operating system**.
- Any suggested mitigation, if you have one.

## What to expect

This is a single-maintainer project, so responses are best-effort rather than bound to a fixed SLA. You
can expect an acknowledgement of your report, an assessment, and, for confirmed issues, a coordinated fix
and disclosure. Credit is given to reporters who want it.

Please give a reasonable amount of time for a fix before any public disclosure.

## Supported versions

Only the **latest release** receives security fixes. Older releases are not patched; please update to
the newest one.

| Version | Supported |
|---|---|
| Latest release | yes |
| Older releases | no |

## Automatic dependency releases

Updates of WOLng's dependencies are merged automatically once their checks pass. At run time WOLng uses
the operating system and its cryptography library, which the operating system updates; the module
`docker-portainer` also uses libcurl (on Linux and macOS the one of the system) and yaml-cpp, and the
Docker modules nlohmann/json. The automatic updates cover these libraries, the build tools and the test
framework. Details:
[RELEASING.md](RELEASING.md#dependency-updates).

## Known limits (by design)

These are documented properties of the protocol, **not** vulnerabilities on their own:

- **Replay:** the service remembers every accepted packet with a password while its code is valid and
  drops the same packet again (`replayed`); for that time after its start it drops all packets with a
  password (`startup_window`). The MAC is not part of the code, though: within the time window a captured
  packet can be sent again with another MAC to another target that grants the same key, or to another
  service, since each service remembers only its own packets.
- **Guessing:** a 6-digit code can be guessed with a probability of about 2 in 10^5 per attempt with the
  default window (every one of the seven actions counts as a hit); failed attempts are rate-limited per
  source address and in total. UDP source addresses can be forged, so an attacker can also use up the rate
  limit of another sender or the total one and block packets with a password for a while.
- **Start without password:** if a target allows it, anyone who can reach the service can start it.
- **One key, many targets:** whoever holds a key can perform every action on every target that grants it.
- **Authenticator apps** can produce codes for "start" only.
- The **sender's key file** is protected like an SSH key: only the user (and on Windows SYSTEM and
  administrators) may read it; WOLng refuses to use it otherwise.
- **Modules** run inside the service with its rights. It loads them only from its protected modules
  folder and only from the same release.
- For Docker targets the service uses the **Docker Engine API** through the daemon socket and the
  **Compose CLI**, which are equivalent to root on that host. It starts, stops, kills and restarts containers and
  stacks; Compose stacks come up as their Compose file says, and `update` pulls images and recreates a
  container with its own settings. It never creates a container from settings of its own. Anyone who can set the labels `de.mo2000.wolng.mac` or
  `de.mo2000.wolng.stack.mac` on a container or in a stack file chooses which MAC reaches it; the action
  still needs a key the target grants.
- The **Portainer API key** is stored as a secret, never in the configuration, and acts with the rights
  of its Portainer user. `verify_tls = no` makes the connection open to a man in the middle.
- The **relay** forwards packets for MAC addresses it does not protect without checking them, and accepts
  packets from the internet if it is reachable from there.
- Service keys are stored in `HKLM\SOFTWARE\WOLng` (encrypted with DPAPI for the machine) or in
  `/etc/wolng` / `/Library/Application Support/WOLng` (root only). Administrators and root can read them.

Genuine security issues include, for example: an action executed without a valid code where one is
required; an action other than the one the code was made for; a code accepted for a key ID that the target
does not grant; command injection through VM names or MAC lists; reading or changing keys without
administrator rights; a crash or hang caused by a packet; or keys or codes appearing in logs.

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
