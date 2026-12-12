# Configuring the WOLng service

This page covers the service `wolngd`. The sender has its own page: [Sender.md](Sender.md). Hyper-V,
libvirt, Docker and your own profiles: [Platforms.md](Platforms.md).

## Where it is stored

| What | Windows | Linux | macOS |
|---|---|---|---|
| Keys | `HKLM\SOFTWARE\WOLng\Keys` | `/etc/wolng/keys` | `/Library/Application Support/WOLng/keys` |
| Secrets | `HKLM\SOFTWARE\WOLng\Secrets` | `/etc/wolng/secrets` | `/Library/Application Support/WOLng/secrets` |
| Configuration | `HKLM\SOFTWARE\WOLng\Config` | `/etc/wolng/wolngd.conf` | `/Library/Application Support/WOLng/wolngd.conf` |
| Grants | `HKLM\SOFTWARE\WOLng\Targets` | `/etc/wolng/wolngd.targets` | `/Library/Application Support/WOLng/wolngd.targets` |

Without a configuration the defaults below apply.

- The `.conf` file is an INI file (UTF-8): `[section]` or `[section argument]`, lines `key = value`,
  comments start with `#` or `;`. A list repeats its key once per value. Yes/no values: `yes`/`no`,
  `true`/`false`, `1`/`0`. Unknown sections and keys are errors; sections of a module that is not
  installed are only reported (`section_unused`).
- On Windows each section is a registry key below `Config` (`[mac AA:BB:CC:DD:EE:FF]` →
  `Mac\AA-BB-CC-DD-EE-FF`, `[profile vbox]` → `Profile\vbox`), each key a value: numbers as `REG_DWORD`,
  text as `REG_SZ`, lists as `REG_MULTI_SZ`, yes/no as `REG_DWORD` 0/1.
- Keys, secrets and grants are changed only with the `key`, `secret` and `target` commands.
- The service reloads the configuration by itself about a second after a change. An invalid new
  configuration is reported in the log and the previous one stays active.
- The storage must belong to administrators/SYSTEM or root and must not be writable for others; the
  service refuses to start otherwise (`not_trusted` in the log). The packages set this up.

MAC addresses may be written as `AA:BB:CC:DD:EE:FF`, `AA-BB-CC-DD-EE-FF`, `AABB.CCDD.EEFF` or
`AABBCCDDEEFF`, in any case.

## Commands

All commands except `version` and `help` need administrator rights.

| Command | Purpose |
|---|---|
| `run [-config <file>] [-log-level <level>]` | run in the foreground, log to the console, Ctrl+C stops; `-config` only on Linux and macOS |
| `service` | used by the service manager |
| `config check` | check configuration, keys and grants; prints every problem, exit code 1 if there is one; also names sections of modules that are not installed |
| `config show` | the effective configuration, defaults included |
| `config set <section> <key> <value>` | change one key; comments and order of the file stay |
| `key generate <key-id> [-comment <text>] [-force]` | create a random key, print it in Base32 and as `otpauth://` URI |
| `key set <key-id> <base32>\|- [-comment <text>]` | store a given key; `-` reads it from standard input |
| `key show <key-id>`, `key list`, `key delete <key-id> [-force]` | `list` never shows keys; `delete` refuses while a grant uses the key, unless `-force` |
| `secret set <name> <value>\|-`, `secret delete <name>`, `secret list` | secrets of modules; `-` reads the value from standard input; `list` shows only names. Names: letters, digits, `-`, `_`, `.` |
| `target grant <target> <key-id>…`, `target revoke <target> <key-id>…` | allow or remove keys for a target |
| `target start-without-totp <target> yes\|no` | allow start packets without a password for a target |
| `target remove <target>`, `target list` | |
| `target scan` | every module with `ok` or `unavailable` and the reason, then every target with ID, name, MACs and state |
| `module list` | every module with version, priority and `loaded` or `skipped` |
| `version`, `help` | |

`config set` writes one value; for a list give all values separated by commas, for a section with an
argument quote it:

```bash
sudo wolngd config set relay forward "192.168.20.255:9,192.168.30.255:9"
sudo wolngd config set "profile vbox" list /usr/local/bin/wolng-vbox-list
```

## Modules and priority

`wolngd` consists of modules; each one brings its own targets:

| Module | Targets | Priority |
|---|---|---|
| `host` | `host`: the computer itself | 100 |
| `hyperv` (Windows) | `hyperv:<VM ID>` | 80 |
| `libvirt` (Linux) | `libvirt:<domain UUID>` | 80 |
| `docker-compose` | `compose:<project>` | 60 |
| `docker-portainer` | `portainer:<endpoint ID>/<stack>` | 55 |
| `docker-container` | `docker:<container name>` | 50 |
| your own profiles | `<profile>:<id>`, for example `vbox:<uuid>` | 40 |
| `relay` | every MAC it forwards or checks (see [Relay](#relay)) | 0 |

A packet names a MAC address. If more than one module claims it, the module with the highest priority
gets the packet and `mac_conflict` is logged. If none claims it, the modules are asked one after the
other, highest priority first, and may reload their lists of machines for it; the relay with priority 0
comes last. Change a priority (0 to 1000) in `[priority]`, by module or profile name:

```ini
[priority]
docker-container = 70
vbox = 45
```

With equal priority, modules go in alphabetical order and profiles in their order in the configuration.

## Targets and grants

The target's grant says which key IDs may send to it.

- In the `target` commands a machine can be given by name, MAC, ID or `<platform>:<name or id>`. If it
  matches more than one target, also across modules, the command lists them and stops. The grant is
  stored under the ID, so renaming a VM keeps it, and a container that is created again with the same
  name keeps it too. A MAC of no machine is a target of the relay.
- A target without a grant accepts nothing. A target with `start-without-totp yes` also accepts the plain
  102-byte magic packet for start; every other action always needs a valid code.
- Grants for targets that no longer exist stay, also when their module is no longer installed;
  `target list` shows them as `missing` until you `target remove` them.
- Without a password, every device that sends a magic packet can start the target. Allow it only where
  that is fine.

## Actions

| Action (`-action`) | Host | VM, container, stack |
|---|---|---|
| `start` | with a valid code: cancels a pending shutdown or restart | start (or resume) |
| `shutdown` | shut down after `shutdown_delay` | shut down after `shutdown_delay` (`[machines]`) |
| `shutdown-now` | shut down now | shut down now |
| `stop` | – | power off |
| `reset` | – | hard reset |
| `restart` | restart after `restart_delay` | restart after `restart_delay` |
| `update` | – | containers and stacks: pull the newest images and recreate |

- During the delay the operating system announces the shutdown of the host ("WOLng: shutdown requested
  by <address>"). A start with a valid code cancels it, also one that was planned some other way.
- A target has at most one pending action. A new shutdown or restart replaces it; `stop`, `reset`,
  `shutdown-now` and `update` drop it and act at once.
- Pending actions on machines are kept by the service and lost when it stops; the host's shutdown is
  planned in the operating system and survives a restart of the service.
- An action that makes no sense in the current state (start of a running VM, stop of a stopped one) is
  only logged (`state_unchanged`).

## Sections

### general

| Key | Default | Meaning |
|---|---|---|
| `listen` | `9` | UDP ports to receive on; list. `<port>` receives on IPv4 and IPv6; `<port> @ <binding>` only on an address (`192.168.1.10`, `fe80::1`), an interface (Linux/macOS name, Windows alias or interface index) or a network (`192.168.1.0/24`) |
| `rebind` | `yes` | follow changes of interfaces and addresses; `no` keeps the state from the start |
| `totp_window` | `1` | time steps (30 s each) accepted before and after the current one, 0 to 10; also how long packets are remembered against replay, and how long after the start packets with a password are dropped: (2 × window + 1) × 30 s |
| `max_failures_per_minute` | `10` | wrong codes per minute per sender address (IPv6: per /64) before its packets with a password are dropped, 1 to 10000 |
| `max_failures_total_per_minute` | `30` | the same over all senders, 1 to 100000 |
| `log_level` | `info` | `debug`, `info`, `warn` or `error` |

### priority

`<module or profile> = <0 to 1000>`; see [Modules and priority](#modules-and-priority).

### host

| Key | Default | Meaning |
|---|---|---|
| `enabled` | `yes` | the host itself is a target |
| `mac` | all MACs of the computer | MACs that mean this host; list. Set it if the host has MACs that also belong to a VM (macvtap, for example), or to use a MAC that belongs to no network card |
| `shutdown_delay` | `60` | seconds from `shutdown` to the shutdown, 0 to 86400; Linux and macOS round up to whole minutes |
| `restart_delay` | `60` | the same for `restart` |

### mac

`[mac <MAC>]` overrides values for one MAC: `shutdown_delay` and `restart_delay`, and for the relay
`forward` and `strip_password`.

### machines

For all modules with machines.

| Key | Default | Meaning |
|---|---|---|
| `cache_ttl` | `10` | minutes until a module loads its list of machines again, 1 to 1440; an unknown MAC also triggers a reload (at most every 10 s) |
| `shutdown_delay` | `60` | delay for `shutdown` of machines, seconds |
| `restart_delay` | `60` | delay for `restart` of machines, seconds |

### hyperv, libvirt, docker, compose

`[hyperv]` on Windows, `[libvirt]` on Linux, `[docker]` and `[compose]` everywhere. See
[Platforms.md](Platforms.md).

| Key | Default | Meaning |
|---|---|---|
| `enabled` | on | `no` switches the module off: `[docker]` the containers (`docker-container`), `[compose]` the stacks (`docker-compose`) |
| `timeout` | 120 (Hyper-V), 60 (libvirt, Docker) | seconds an action or the loading of the list may take; `[docker]` for containers and stacks |
| `update_timeout` (docker) | 600 | seconds `update` may take, for containers and stacks |
| `uri` (libvirt) | `qemu:///system` | libvirt connection |
| `socket` (docker) | `/var/run/docker.sock`, Windows `\\.\pipe\docker_engine` | Docker Engine API, for containers and stacks |
| `stacks` (compose) | none | directory of a stack, one per line; `*` and `?` in the last part match several |
| `command` (compose) | `docker compose` | Compose CLI, without a shell like the commands of a profile |

### portainer

Module `docker-portainer`; see [Platforms.md](Platforms.md#portainer-stacks).

| Key | Default | Meaning |
|---|---|---|
| `enabled` | on | `no` switches the module off |
| `url` | none | `https://<host>:<port>` of Portainer; without it the module has no targets |
| `api_key` | `portainer` | name of the secret that holds the API key |
| `verify_tls` | `yes` | `no` accepts any certificate, for example a self-signed one |
| `timeout` | 60 | seconds an action or the loading of the list may take |
| `update_timeout` | 600 | seconds `update` may take |

### profile

`[profile <name>]` adds your own platform built from commands; see
[Platforms.md](Platforms.md#own-profiles).

### relay

The `relay` module forwards packets into other networks; it never acts on them itself. With priority 0
it gets every MAC that no other module claims, after their lists of machines were reloaded for it; a
machine or the host wins over a `[mac …] forward` of its MAC (logged as `mac_conflict`). Without `forward`
destinations nothing is forwarded.

| Key | Default | Meaning |
|---|---|---|
| `forward` | none | destinations; list of `<IPv4>:<port>`, `[<IPv6>]:<port>` or `<hostname>:<port>`, each optionally `@ <interface>`. Broadcast addresses are allowed |
| `forward_unknown` | `yes` | forward every MAC; `no` only MACs with a `[mac …]` section |
| `protect_mode` | `off` | `include`: check the MACs in `protect`; `exclude`: check all others; `off`: check nothing |
| `protect` | none | list of MACs for `protect_mode` |
| `strip_password` | `no` | forward checked start packets without the password (102 bytes), for network cards that do not accept one |
| `forward_rate`, `forward_burst` | `10`, `20` | forwards per second and burst per sender address |
| `dedup_window` | `2` | seconds in which the same packet is forwarded only once (stops loops between relays); 0 switches it off |

A checked MAC needs a grant (`wolngd target grant <MAC> <key-id>`), and only packets with a valid code
for it are forwarded. Unchecked packets are forwarded as they are, with or without a password.

Example: a relay that wakes a physical computer in its network only for valid codes, and passes on
everything else to a second network:

```ini
[general]
listen = 9

[relay]
forward = 192.168.20.255:9
protect_mode = include
protect = 00:11:22:33:44:66

[mac 00:11:22:33:44:66]
forward = 192.168.10.255:9
strip_password = yes
```

## Log

Each line is an event with `key=value` fields; event names and fields stay English in every language.
Keys and codes are never logged.

| Event | Meaning |
|---|---|
| `started`, `stopped` | service started or stopped, with version, configuration and endpoints |
| `config_invalid`, `config_reloaded`, `not_trusted` | configuration rejected, reloaded, or storage with unsafe rights |
| `section_unused` | a section or `[priority]` entry of a module that is not installed |
| `module_loaded`, `module_skipped`, `module_dir_insecure` | a module file loaded or skipped, with the reason; the modules folder has unsafe rights |
| `listen_failed`, `listen_changed` | a port could not be bound; the active endpoints changed |
| `platform_unavailable`, `cache_loaded`, `cache_bad_line`, `stack_invalid` | modules and their lists of machines |
| `mac_conflict` | a MAC claimed by more than one target; the winning one comes first |
| `executed`, `state_unchanged`, `action_failed` | result of an action; `update` gives `state_unchanged` with `up_to_date` or `pinned` |
| `command_output` | output of a successful command of a profile, at `log_level = debug` |
| `pending_scheduled`, `pending_canceled`, `pending_dropped` | delayed shutdown or restart |
| `discarded` | packet dropped, with `reason` |
| `ambiguous`, `rate_limited` | code fits several actions; too many wrong codes |
| `forwarded`, `forward_failed` | relay |

Reasons of `discarded`: `bad_length`, `bad_sync`, `bad_mac_repeat`, `bad_mac`, `bad_keyid`, `bad_code`
(malformed packet), `unknown_target`, `totp_required`, `unknown_key`, `key_not_granted`, `code_invalid`,
`action_not_supported`, `replayed` (the same packet was accepted before), `startup_window` (packet with a
password shortly after the start, see [`totp_window`](#general)), `loop`, `duplicate`.

A `code_invalid` with a correct key usually means a wrong clock: at `log_level = debug`, the event
`verified` shows the time step `offset` of every accepted packet.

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
