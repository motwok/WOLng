# Releasing WOLng

WOLng is released as packages attached to a GitHub release, with
[Semantic Versioning](https://semver.org) (0.x before 1.0):

- Windows: one MSI per program and architecture (`x64`, `arm64`), the service MSI with one feature per module,
  and a ZIP of the sender;
- Linux: `.deb` and `.rpm` per program and per module and architecture (`amd64`/`x86_64`, `arm64`/`aarch64`);
- macOS: one `.pkg` per program, the service package with one choice per module, Apple Silicon (arm64) only;
- `SHA256SUMS` over all files.

**Every merge into `master` that changes the product is a release**, that is changes to `src/`, `l10n/`,
`packaging/`, the CMake files or `vcpkg.json`. Merges that only touch documentation, tests or CI build
nothing new; they are listed in the next real release. There is no manual release step: merging a pull
request is the approval.

## Workflows at a glance

| Workflow | File | Trigger | What it does |
|---|---|---|---|
| **Build** | `build.yml` | PR to `master`, push to `master`, started by the auto-merge | Builds and tests on Windows and Linux (x64 and arm64) and macOS (Apple Silicon) and checks coverage. On `master`, if the product changed since the last release, it builds all packages, smoke-tests them and then publishes the release `vX.Y.Z` with the packages. |
| **Release Drafter** | `release-drafter.yml` | PR events, push to `master` | Labels pull requests from their Conventional Commit titles and keeps the release notes of the next version up to date. |
| **Dependabot** | `.github/dependabot.yml` | daily | Opens PRs for the GitHub Actions used and the test framework (`vcpkg.json`). |
| **Dependabot auto-merge** | `dependabot-automerge.yml` | daily | Merges the Dependabot PRs whose checks are green and then starts the Build workflow, because a merge made by the workflow token starts no build of its own. |

All actions are pinned to a commit SHA (with the version as a comment); Dependabot moves the pins.

## Release flow

```mermaid
flowchart LR
  O[maintainer merges a PR] --> M[master]
  D[Dependabot PR, auto-merged when green] --> M
  M --> C{product files<br/>changed since last release?}
  C -- "no (docs, tests, CI)" --> Q[no release,<br/>listed in the next one]
  C -- yes --> B[Build workflow:<br/>tests, coverage 100%,<br/>packages for all platforms]
  B --> T{smoke test:<br/>install each package,<br/>version and packet round trip}
  T -- ok --> R[publish release vX.Y.Z<br/>with all packages]
  T -- fails --> N[no release, nothing published,<br/>GitHub notifies the maintainer]
```

1. A change is merged into `master` through a PR (feature branch, squash merge).
2. The Build workflow runs all tests on every platform; below 100% test coverage it fails.
3. It takes the next version from Release Drafter and builds every package with that version.
4. The **smoke test** installs each package on its platform, checks that the programs report the
   release version and that a packet sent by `wolng` passes through `wolngd` as relay. If it fails, there
   is no release, nothing is published and GitHub notifies the maintainer.
5. Only then the release `vX.Y.Z` is published on exactly that commit, with notes generated from the
   merged pull requests and all packages attached. A version never exists without its packages.

Releases are only made from the tip of `master`; a manual run on another branch or an older commit builds
and tests but releases nothing.

## Version numbers

The next version follows from the labels of the merged pull requests:

| Labels | Version step |
|---|---|
| `breaking` | major |
| `feature`, `enhancement` | minor |
| anything else (`fix`, `docs`, `chore`, `dependencies`, no label) | patch |

Labels are set automatically from Conventional Commit titles (`feat:`, `fix:`, `docs:`, ...).
Pull requests from forks are the exception, because their token is read-only: set the label by hand
before merging.

## Dependency updates

At run time WOLng depends on the operating system and its cryptography library (CNG, OpenSSL
libcrypto, CommonCrypto); security fixes for those come with the operating system's own updates. The module
`docker-portainer` uses libcurl (Linux and macOS: the system's) and yaml-cpp, the Docker modules
nlohmann/json; these come from vcpkg and are built in. Dependabot keeps the GitHub Actions and the vcpkg
baseline current; it waits **3 days** after a new version appears before proposing it (cooldown), and an
update is merged only with a green build. Updates release nothing on their own; the next release ships
them.

## Rollback

Releases are never rebuilt. To go back, install the packages of an earlier release.

## Code signing

The packages are not signed. Windows SmartScreen may warn when an MSI is run; on macOS the `.pkg` must be
opened with right-click -> Open, or after `xattr -d com.apple.quarantine <file>`.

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
