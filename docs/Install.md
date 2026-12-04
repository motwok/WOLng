# Installing WOLng

1. Install the service `wolngd` on the machine that should act on the packets, and the sender `wolng`
   on the machines you send from.
2. Create a key on the service host, grant it to the targets and copy it to the sender.
3. Open the UDP port in the firewall.
4. Linux: enable the service. Windows and macOS start it during installation.

`wolngd` consists of modules; each one handles its own kind of target:

| You want to … | Module |
|---|---|
| shut down or restart the computer itself | `host` |
| start and stop Hyper-V VMs on Windows | `hyperv` |
| start and stop libvirt VMs (KVM/QEMU) on Linux | `libvirt` |
| start and stop Docker containers or Compose stacks | `docker-container`, `docker-compose` |
| control anything else with your own commands (VirtualBox, scripts) | your own [profiles](Platforms.md#own-profiles) |
| wake machines in another network, or from the internet | `relay`, on a host in that network |

All modules are part of the `wolngd` package; a module whose platform is missing reports itself as
unavailable and the others keep working. Run one `wolngd` per host: a second one would act on the same
packets twice and compete for the port.

## Requirements

- Windows 10 1607 / Windows Server 2016 or newer, x64 or ARM64.
- Linux with systemd and OpenSSL 3 (`libcrypto.so.3`), glibc 2.35 or newer, x64 or ARM64.
  For libvirt VMs: libvirt 8.0 or newer.
- macOS on Apple Silicon, a version Apple still provides security updates for.
- Docker targets: Docker Engine or Docker Desktop with API 1.43 or newer (Docker 24+).
- Correct clocks on sender and receiver (NTP). Codes are valid for 30 s, with one step of tolerance by
  default ([`totp_window`](Configuration.md#general)).

Downloads: the [latest release](https://github.com/motwok/WOLng/releases/latest). `SHA256SUMS` lists the
checksums of all files.

## Windows

| File | Content |
|---|---|
| `wolngd-X.Y.Z-<arch>.msi` | service `WOLng` |
| `wolng-X.Y.Z-<arch>.msi` | sender `wolng`, adds the program folder to `PATH` |
| `wolng-X.Y.Z-windows-<arch>.zip` | sender `wolng.exe` without installation |

`<arch>` is `x64` or `arm64`. Install by double-click or silently:

```powershell
msiexec /i wolngd-X.Y.Z-x64.msi /qn
```

- Programs go to `C:\Program Files\WOLng\`. The service runs as LocalSystem, starts automatically and is
  restarted after a failure.
- Configuration, keys, secrets and grants live in `HKLM\SOFTWARE\WOLng`, readable only by administrators
  and SYSTEM. The key stays when you uninstall; delete it by hand if you want to remove everything.
- The packages are not signed; SmartScreen may ask once before the installation.
- Log: Event Viewer, *Windows Logs → Application*, source `WOLng`.

## Linux

| Package | Content |
|---|---|
| `wolng` | sender |
| `wolngd` | service with all modules, unit `wolngd.service` |
| `wolng-common` | translations and license; installed automatically with the others |

Debian, Ubuntu and derivatives:

```bash
sudo apt install ./wolng-common_X.Y.Z_amd64.deb ./wolngd_X.Y.Z_amd64.deb
```

Fedora, RHEL and derivatives:

```bash
sudo dnf install ./wolng-common-X.Y.Z-1.x86_64.rpm ./wolngd-X.Y.Z-1.x86_64.rpm
```

The service is **not** enabled by the package: set up keys and grants first (next section), then

```bash
sudo systemctl enable --now wolngd
```

- Programs go to `/usr/bin`, the unit to `/usr/lib/systemd/system`.
- Configuration, keys, secrets and grants live in `/etc/wolng` (owned by root, mode 0700). It stays when
  you remove the packages.
- The `libvirt` module works only if the libvirt library is installed (`libvirt0` on Debian and Ubuntu,
  `libvirt-libs` on Fedora and RHEL); without it, `wolngd` still serves all other modules.
- Log: `journalctl -u wolngd`.

## macOS

| File | Content |
|---|---|
| `wolng-X.Y.Z-macos-arm64.pkg` | sender `wolng` |
| `wolngd-X.Y.Z-macos-arm64.pkg` | service (host, relay, Docker and your own profiles), LaunchDaemon `de.mo2000.wolng.wolngd` |

### Gatekeeper

The packages are not signed or notarized. A double-click therefore ends with "cannot be opened because
it is from an unidentified developer". Either

- open *System Settings → Privacy & Security*, scroll to the message about the package and choose
  *Open Anyway*, or
- remove the quarantine flag and install from the terminal:

```bash
xattr -d com.apple.quarantine wolngd-X.Y.Z-macos-arm64.pkg
sudo installer -pkg wolngd-X.Y.Z-macos-arm64.pkg -target /
```

- Programs go to `/usr/local/bin`, translations to `/usr/local/lib/wolng`.
- Configuration, keys, secrets and grants live in `/Library/Application Support/WOLng` (owned by root,
  mode 0700).
- The LaunchDaemon in `/Library/LaunchDaemons` is loaded during installation and runs as root.
- Log: `log show --predicate 'subsystem == "de.mo2000.wolng"' --last 1h`.
- Docker Desktop: see [Platforms.md](Platforms.md#docker-desktop).

## First setup

All service commands need administrator rights (Windows: an elevated prompt; Linux and macOS: `sudo`).

1. Create a key on the service host. It prints the key (Base32) and an `otpauth://` URI:

   ```bash
   sudo wolngd key generate 1 -comment "laptop"
   ```

   Key IDs are numbers from 1 to 16777215.

2. Allow the key for a target. `host` is the computer itself; for VMs and containers use the name, MAC
   or ID from `target scan` (see [Configuration.md](Configuration.md#targets-and-grants)):

   ```bash
   sudo wolngd target grant host 1
   sudo wolngd target list
   ```

3. Copy the key to the sender and add the target there (no administrator rights needed):

   ```bash
   wolng key set 1 -            # reads the key from standard input
   wolng target add office 00:11:22:33:44:55 192.168.1.10 -keyid 1
   wolng office -action shutdown
   ```

4. Check the configuration: `sudo wolngd config check` prints every problem, or nothing.

Changes made with `config set`, `key`, `secret` and `target` take effect without a restart.

The `otpauth://` URI can be imported into an authenticator app (as a QR code, for example). Such an app
can only produce codes for **start** (see [Sender.md](Sender.md#codes-from-an-authenticator-app)).

## Firewall

The service receives UDP on port 9 unless [`listen`](Configuration.md#general) says otherwise. None of
the packages changes the firewall. The sender only sends and needs no rule.

Windows (elevated PowerShell):

```powershell
New-NetFirewallRule -DisplayName "WOLng service" -Direction Inbound -Protocol UDP -LocalPort 9 `
    -Program "$env:ProgramFiles\WOLng\wolngd.exe" -Action Allow
```

Linux with ufw or firewalld:

```bash
sudo ufw allow 9/udp
sudo firewall-cmd --permanent --add-port=9/udp && sudo firewall-cmd --reload
```

macOS, only if the application firewall is on:

```bash
sudo /usr/libexec/ApplicationFirewall/socketfilterfw --add /usr/local/bin/wolngd
sudo /usr/libexec/ApplicationFirewall/socketfilterfw --unblockapp /usr/local/bin/wolngd
```

Broadcasts (`255.255.255.255` or the broadcast address of the network) only reach machines in the same
network. To reach a host in another network, send to its address directly or put a
[relay](Configuration.md#relay) into that network; from the internet, forward a UDP port of the router to
the relay.

## Uninstalling

- Windows: *Settings → Apps*, or `msiexec /x <file>.msi /qn`.
- Linux: `sudo apt remove wolngd` or `sudo dnf remove wolngd`; the service is stopped first.
- macOS has no uninstaller for packages:

  ```bash
  sudo launchctl bootout system/de.mo2000.wolng.wolngd
  sudo rm /Library/LaunchDaemons/de.mo2000.wolng.wolngd.plist /usr/local/bin/wolngd
  sudo pkgutil --forget de.mo2000.wolng.wolngd
  ```

  `/usr/local/lib/wolng` belongs to all WOLng packages; remove it with the last one.

Configuration and keys stay on every system; delete `HKLM\SOFTWARE\WOLng`, `/etc/wolng` or
`/Library/Application Support/WOLng` to remove them as well.
