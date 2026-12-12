# The sender `wolng`

```
wolng <name|MAC> [<address>[:<port>]] [-action start|shutdown|shutdown-now|stop|reset|restart|update]
      [-config <file>] [-keyid <key-id>] [-key <base32>|-] [-code <6 digits>] [-port <port>]
wolng key generate|set|show|delete|list ...
wolng target add <name> <MAC> [<address>[:<port>]] [-keyid <key-id>]
wolng target remove <name>
wolng target list
wolng version
wolng help
```

The sender needs no administrator rights. Options and arguments may come in any order.

## Sending

```bash
wolng 00:11:22:33:44:55                                  # start, broadcast 255.255.255.255:9
wolng 00:11:22:33:44:55 192.168.1.10 -keyid 1            # start with code, to one address
wolng 00:11:22:33:44:55 [2001:db8::10]:4009 -keyid 1 -action restart
wolng office -action shutdown                            # target from the sender's file
```

- Address: IPv4, IPv6 (in brackets when a port follows) or a host name (the first address, IPv4
  preferred). Without one, the address of the named target, otherwise `255.255.255.255`.
- Port: `-port`, then the port in the address, then the port of the named target, otherwise 9.
- Key ID: `-keyid`, then the one of the named target, then `[general] keyid` of the file.
- With a key ID the sender adds the 6-byte password (key ID and code); without one it sends a plain magic
  packet, which only starts targets allowed to start without a password.
- Every action except `start` needs a key.
- If the code for the action happens to equal the code of another action in the neighbouring time steps,
  the sender waits for the next time step (up to 30 s) and says so; the receiver could not tell the
  actions apart otherwise.

Exit codes: 0 sent, 1 error (file, key, network), 2 wrong usage. Messages go to standard error.

## Keys and targets

The sender keeps its keys and targets in `wolng.conf`:

| OS | Folder |
|---|---|
| Windows | `%APPDATA%\WOLng\` |
| Linux | `$XDG_CONFIG_HOME/wolng/`, otherwise `~/.config/wolng/` |
| macOS | `~/Library/Application Support/WOLng/` |

or the file given with `-config`. The commands write it; it is an INI file you can also edit:

```ini
[general]
keyid = 1

[key 1]
secret = JBSWY3DPEHPK3PXP
comment = office

[target office]
mac = 00:11:22:33:44:55
address = 192.168.1.10
port = 9
keyid = 1
```

The file holds secrets. The sender creates it readable only for you and refuses to use it when others
can read or write it; the message tells you how to fix the rights (`chmod 600 <file>`, or `icacls` on
Windows).

`-key <base32>` uses a key without storing it. It ends up in the shell history and the process list, so
the sender warns; `-key -` reads it from standard input instead.

## Codes from an authenticator app

For `start` the code is a standard TOTP (SHA1, 6 digits, 30 s), so an authenticator app can produce it:
import the `otpauth://` URI from `key generate` on the service host, then

```bash
wolng 00:11:22:33:44:55 192.168.1.10 -keyid 1 -code 123456
```

The app cannot produce codes for the other actions: their codes include the action, so a captured start
packet cannot be turned into a shutdown.

## What protects a packet

- The code depends on the key, the time and the action; it changes every 30 s.
- The service accepts each packet with a password only once while its code is valid. The same action to
  the same target twice within one 30-s step is the same packet: the second one is dropped (`replayed`);
  send it again in the next step.
- After the service starts, it drops all packets with a password for as long as a code can stay valid
  (90 s with the default window), so that a packet accepted before the restart cannot act again.
- The MAC is not part of the code: within its time window a captured packet can be sent with another MAC
  to another target that grants the same key. Use separate keys for targets that need it, and keep
  `totp_window` small.
- Wrong codes are limited per sender address and in total ([`max_failures_per_minute`](Configuration.md#general)).
- Anyone who has a key can send every action to every target that grants it. Use one key per person or
  device so that you can revoke it alone.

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
