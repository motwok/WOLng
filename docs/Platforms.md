# Platforms

`wolngd` controls machines on several platforms at the same time, one module per platform:

| Module | Platform in the target ID | Runs on | Targets |
|---|---|---|---|
| `hyperv` | `hyperv` | Windows | Hyper-V VMs |
| `libvirt` | `libvirt` | Linux | libvirt domains (KVM/QEMU and other libvirt drivers) |
| `docker-container` | `docker` | all | Docker containers |
| `docker-compose` | `compose` | all | Docker Compose stacks |
| `docker-portainer` | `portainer` | all | Compose stacks managed by Portainer |
| your own profile | the profile name | all | whatever your commands control |

A packet names a MAC; the service asks all modules, and the host, whether the MAC is theirs. A MAC that
belongs to more than one target goes to the module with the highest
[priority](Configuration.md#modules-and-priority), and `mac_conflict` is logged.

A module that is not available (Hyper-V not installed, no libvirt library, Docker not running, the
program of a profile missing) is logged as `platform_unavailable`; everything else keeps working.
`target scan` shows every module with `ok` or `unavailable` and the reason, then every target:

```
$ sudo wolngd target scan
host	ok
relay	ok
docker-container	ok
docker-compose	ok
libvirt	ok
host	server01	52:54:00:AA:BB:01	-
docker:pihole	pihole	02:42:AC:11:00:05	running
compose:nextcloud	nextcloud	02:00:00:00:10:01	exited
libvirt:0f1e2d3c-…	web01	52:54:00:12:34:56	running
```

The packet only has to reach the service: send it to the address of the service host, or as broadcast
into its network. The MAC in the packet only selects the target.

## Hyper-V

- Needs the Hyper-V role. The service runs as LocalSystem; `wolngd target scan` needs an elevated
  prompt or membership in *Hyper-V Administrators*.
- Target ID: `hyperv:<VM ID>` (the GUID of `Get-VM | Select Name, Id`). MACs: all network adapters of the
  VM, static or dynamic. Hyper-V assigns a dynamic MAC only at the first start; until then the VM cannot
  be found by MAC. Give it a static MAC (`Set-VMNetworkAdapter -StaticMacAddress`) to avoid that.
- `start` also resumes a saved or paused VM. `stop` turns it off, `reset` resets it.
- `shutdown`, `shutdown-now` and `restart` use the *Shutdown* integration service and need a guest that
  answers it (Windows, or Linux with the Hyper-V integration services). While the guest boots or without
  it, the action fails with a message instead of falling back to `stop`.

## libvirt

- Needs the libvirt library 8.0 or newer (`libvirt0` or `libvirt-libs`); `wolngd` loads it when it
  starts and works without it for the other modules.
- Connection: `[libvirt] uri`, default `qemu:///system`.
- Target ID: `libvirt:<domain UUID>`. MACs: the `<mac address=…>` of every `<interface>` of the domain.
- `start` starts a shut-off or crashed domain. `shutdown` and `shutdown-now` send an ACPI shutdown (the
  guest decides), `stop` destroys (powers off), `reset` resets, `restart` reboots.

## Docker

`docker-container` uses the Docker Engine API on `[docker] socket` (no Docker CLI needed),
`docker-compose` the Compose CLI with that socket, `docker-portainer` only the Portainer API.

### Containers

Target ID: `docker:<container name>`. A container is found by

- the label `de.mo2000.wolng.mac` with one or more MACs separated by commas, and
- the MAC addresses of the container in its Docker networks.

Network MACs change whenever a container is created again (unless it has a fixed `mac_address`);
labels do not. Use a label for containers that are recreated, for example by updates:

```bash
docker run -d --name pihole --label de.mo2000.wolng.mac=02:42:00:00:00:05 pihole/pihole
```

Any MAC works, as long as it is unique in your network; locally administered ones (second digit 2, 6, A
or E) cannot clash with real hardware. The grant stays when the container is recreated with the same
name. After `docker rm` the target is `missing`; WOLng never creates containers.

Actions: `start`, `stop` (with the container's stop timeout, default 10 s) for `shutdown` and
`shutdown-now`, `kill` for `stop`, `restart` without waiting for `reset`, `restart` for `restart`.

`update` pulls the image of the container. If the registry has a newer one, the container is stopped and
recreated under its name with the new image and its own settings: environment, command, labels, ports,
volumes, networks and MAC stay, defaults of the old image give way to those of the new one. The old
container is removed, its volumes stay; on an error it is restored. An image pinned by digest
(`@sha256:`) is left alone (`pinned`). Containers of a Compose project are updated through their stack.
Registry logins are not supported, so private images fail at the pull.

### Compose stacks

Target ID: `compose:<project>`. The module runs the Compose CLI (`docker compose`, 2.20 or later) with
`DOCKER_HOST` set to `[docker] socket`. It knows the stacks in the directories of `[compose] stacks` and
those of existing containers (label `com.docker.compose.project.working_dir`). A stack is a target if one of
its services carries the label `de.mo2000.wolng.stack.mac` in the Compose file:

```yaml
services:
  app:
    image: nextcloud
    depends_on: [db]
    labels:
      de.mo2000.wolng.stack.mac: "02:00:00:00:10:01"
  db:
    image: mariadb
```

```ini
[compose]
stacks = /srv/nextcloud
stacks = /srv/stacks/*
```

- Actions: `up -d` for `start`, `stop` for `shutdown` and `shutdown-now`, `kill` for `stop`,
  `restart --timeout 0` for `reset`, `restart` for `restart`, each with `--project-directory` and
  `--project-name`.
- `update` runs `pull`, then `up -d`; if `pull` fails, nothing is recreated.
- `start` runs unless every service has a running container; the other actions run if one container runs.
- A stack from `[compose] stacks` stays a target after `docker compose down`, so `start` brings it up again;
  a stack known only from its containers is `missing` once they are gone.
- A directory whose Compose file fails `docker compose config`, or a second directory with the same project
  name, is skipped with `stack_invalid` in the log.
- The Compose CLI takes registry credentials from the Docker configuration of the service user (root or
  SYSTEM).

### Portainer stacks

Target ID: `portainer:<endpoint ID>/<stack name>`, for example `portainer:2/nextcloud`. The module talks to
the Portainer API (CE or BE 2.19 or later) over HTTPS with an API key; it needs no Docker on the host of the
service. Create an access token in Portainer (*My account → Access tokens*) and store it as a secret:

```bash
sudo wolngd secret set portainer -
sudo wolngd config set portainer url https://portainer.example:9443
```

- Compose stacks only. A stack is a target if one of its services carries the label
  `de.mo2000.wolng.stack.mac` in the stack file (map or list form); write it literally, variables are not
  replaced. Stopped stacks are targets too.
- Actions: `start` and `stop` of Portainer for `start`, `shutdown` and `shutdown-now`, both for
  `restart`. `stop` and `reset` are not supported: Portainer has no kill and no hard restart of a stack.
- `start` runs only on a stopped stack, `shutdown`, `shutdown-now` and `restart` only on a running one.
- `update` redeploys a stack from Git with the newest images; any other stack again with its file, its
  environment variables and the newest images. Nothing is pruned.
- `verify_tls = no` accepts a self-signed certificate. Otherwise the certificate must be trusted by the
  system (Windows certificate store, the CA bundle of Linux and macOS).
- A missing secret or a rejected key makes the module unavailable; `target scan` shows the reason.

### Docker Desktop

Docker Desktop runs only while a user is logged in and has started it; otherwise the modules are
unavailable until it runs again.

- Windows: the default `\\.\pipe\docker_engine` reaches Docker Desktop.
- macOS: either turn on *Settings → Advanced → Allow the default Docker socket to be used*, or point the
  service at the socket of the user:

  ```bash
  sudo wolngd config set docker socket /Users/<name>/.docker/run/docker.sock
  ```

## Own profiles

A profile turns commands into a platform: for VirtualBox, other hypervisors or your own scripts. The
profile name is the platform name in the target ID and its name in `[priority]` (default 40); the names
of modules and platforms (`host`, `relay`, `hyperv`, `libvirt`, `docker`, `compose`, `portainer`,
`docker-container`, `docker-compose`, `docker-portainer`, …) are reserved.

| Key | Meaning |
|---|---|
| `list` | required; prints one line per MAC: `MAC<Tab>ID<Tab>Name` |
| `status` | prints the state in its first line; without it, actions run in any state |
| `start`, `shutdown`, `shutdown_now`, `stop`, `reset`, `restart` | command per action; a missing one means the action is not supported |
| `running_states` | states printed by `status` that mean "running"; list, default `running` |
| `timeout` | seconds a command may run, default 60 |
| `run_as` | Linux and macOS only: user to run the commands as, with their groups and `HOME`; default root |

- A command is a program and its arguments, separated by spaces; `"…"` groups, `\"` and `\\` escape
  inside. No shell is involved: pipes, `$VAR` or `*` need a script.
- An argument that is exactly `{mac}`, `{id}` or `{name}` is replaced by the value of the target.
- The program is found by its absolute path or the `PATH` of the service (macOS: `/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin`).
- Output of failed commands goes to the log; at `log_level = debug` also of successful ones.

### Example: VirtualBox (Linux, macOS)

VirtualBox keeps VMs per user, so the profile runs as that user. A small script provides the list and
the state:

```sh
#!/bin/sh
# /usr/local/bin/wolng-vbox: "list" prints MAC, UUID and name per network adapter; "state <uuid>" the state.
case "$1" in
list)
    VBoxManage list vms | while read -r line; do
        name=${line%\"*}
        name=${name#\"}
        uuid=${line##*\{}
        uuid=${uuid%\}}
        VBoxManage showvminfo "$uuid" --machinereadable |
            sed -n 's/^macaddress[0-9]*="\(.*\)"$/\1/p' |
            while read -r mac; do printf '%s\t%s\t%s\n' "$mac" "$uuid" "$name"; done
    done
    ;;
state)
    VBoxManage showvminfo "$2" --machinereadable | sed -n 's/^VMState="\(.*\)"$/\1/p'
    ;;
esac
```

```ini
[profile vbox]
run_as = alice
list = /usr/local/bin/wolng-vbox list
status = /usr/local/bin/wolng-vbox state {id}
running_states = running
start = VBoxManage startvm {id} --type headless
shutdown = VBoxManage controlvm {id} acpipowerbutton
shutdown_now = VBoxManage controlvm {id} acpipowerbutton
stop = VBoxManage controlvm {id} poweroff
reset = VBoxManage controlvm {id} reset
```

Targets are then `vbox:<uuid>`, for example `sudo wolngd target grant vbox:<uuid> 1`, or by name:
`sudo wolngd target grant "My VM" 1`.

On Windows a profile works the same way, without `run_as`; scripts run through their
interpreter, for example `list = powershell -NoProfile -File C:\Scripts\list.ps1`.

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
