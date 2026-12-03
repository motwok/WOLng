# WOLng

[![Release](https://img.shields.io/github/v/release/motwok/WOLng)](https://github.com/motwok/WOLng/releases/latest)
![Platforms](https://img.shields.io/badge/platforms-windows%20%7C%20linux%20%7C%20macos%20(Apple%20Silicon)-blue)
[![License](https://img.shields.io/github/license/motwok/WOLng)](LICENSE)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20Me-ff5e5b?logo=ko-fi&logoColor=white)](https://ko-fi.com/motwok)

Wake-on-LAN for virtual machines and hosts, with more than just "wake": start, shut down, stop, reset
and restart, protected by a time-based one-time password that also covers the action.

> **Status:** in development, no release yet.

## Programs

| Program | Runs on | What it does |
|---|---|---|
| `wolng` | Windows, Linux, macOS | Sends a packet with an action and a one-time password |
| `wolng-hyperv` | Windows | Service: controls the Hyper-V VMs and the Docker containers and Compose stacks of the host, shuts down or restarts the host |
| `wolng-vmd` | Linux (libvirt, Docker), macOS (Docker) | Service: the same for libvirt VMs and Docker containers and Compose stacks |
| `wolng-relay` | Windows, Linux, macOS | Service: forwards packets into other networks, optionally checks them first |
| `wolng-hostd` | Windows, Linux, macOS | Service: shuts down or restarts its own computer |

## How it works

```mermaid
flowchart LR
  S[wolng] -->|UDP, magic packet + 6-byte password| R[wolng-relay]
  S --> H[wolng-hyperv / wolng-vmd]
  R --> H
  R --> D[wolng-hostd]
  H -->|start, shut down, stop, reset, restart| V[VMs, containers, stacks]
  H -->|shut down, restart| O[host]
  D --> O
```

- The packet is a standard magic packet (102 bytes) or a magic packet with a 6-byte SecureOn password
  (108 bytes): a 3-byte key ID and a 6-digit code.
- The code is a TOTP (RFC 6238, HMAC-SHA1, 30 s) whose counter also carries the action, so a captured
  "start" cannot be turned into "stop". For "start" it is the plain TOTP an authenticator app shows.
- Starting without a password can be allowed per target; every other action always needs a valid code.
- Shutdown and restart wait a configurable time; the operating system announces it, and a valid start
  packet cancels it.

## Documentation

- [Install.md](docs/Install.md): packages for Windows, Linux and macOS, first setup, firewall,
  Gatekeeper.
- [Configuration.md](docs/Configuration.md): commands, targets and grants, every configuration key, relay,
  log events.
- [Platforms.md](docs/Platforms.md): Hyper-V, libvirt, Docker containers and Compose stacks (labels),
  your own profiles.
- [Sender.md](docs/Sender.md): sending, keys, codes from an authenticator app.

## Support Me

If WOLng helps you, you can support it: [Buy Me a Coffee](https://ko-fi.com/motwok)

## License

[GNU AGPL v3 or later](LICENSE). See [NOTICE](NOTICE).
