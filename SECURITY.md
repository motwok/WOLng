# Security Policy

The WOLng services run as LocalSystem or root, accept packets from the network and can start, shut down
and restart virtual machines and computers. That makes them security-sensitive by nature, and reports are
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
only the operating system and its cryptography library, which the operating system updates; the
automatic updates cover the build tools and the test framework. Details:
[RELEASING.md](RELEASING.md#dependency-updates).

## Known limits (by design)

These are documented properties of the protocol, **not** vulnerabilities on their own:

- **Replay within the time window:** there is deliberately no replay lock. A captured valid packet can be
  sent again while its code is valid (with the default window of one step on each side up to 90 s) and
  acts again.
- **Guessing:** a 6-digit code can be guessed with a probability of about 3 in 10^6 per attempt with the
  default window; failed attempts are rate-limited per source address. UDP source addresses can be
  forged, so an attacker can also use up the rate limit of another sender.
- **Start without password:** if a target allows it, anyone who can reach the service can start it.
- **One key, many targets:** whoever holds a key can perform every action on every target that grants it.
- **Authenticator apps** can produce codes for "start" only.
- The **sender's key file** is protected like an SSH key: only the user (and on Windows SYSTEM and
  administrators) may read it; WOLng refuses to use it otherwise.
- For Docker targets the services use the **Docker Engine API** through the daemon socket, which is
  equivalent to root on that host. They only start, stop, kill and restart existing containers and Compose
  stacks; they never create, remove or recreate containers. Anyone who can set the labels
  `de.mo2000.wolng.mac` or `de.mo2000.wolng.stack.mac` on a container chooses which MAC reaches it; the
  action still needs a key the target grants.
- The **relay** forwards packets for MAC addresses it does not protect without checking them, and accepts
  packets from the internet if it is reachable from there.
- Service keys are stored in `HKLM\SOFTWARE\WOLng` (encrypted with DPAPI for the machine) or in
  `/etc/wolng` / `/Library/Application Support/WOLng` (root only). Administrators and root can read them.

Genuine security issues include, for example: an action executed without a valid code where one is
required; an action other than the one the code was made for; a code accepted for a key ID that the target
does not grant; command injection through VM names or MAC lists; reading or changing keys without
administrator rights; a crash or hang caused by a packet; or keys or codes appearing in logs.
