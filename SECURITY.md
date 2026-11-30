# Security policy

## Supported versions

Security fixes are made for the latest release only.
Please update to the [latest release](https://github.com/ffscz/oksnap/releases/latest) before&nbsp;reporting.

## Reporting a vulnerability

Please do not report security problems in public issues or discussions.

Report them privately through GitHub:
[Report a vulnerability](https://github.com/ffscz/oksnap/security/advisories/new).

Please include the OKSnap version, your Windows version and the steps to reproduce.
You will get an answer within a week. When the problem is confirmed, a fixed release is published
and you are credited in the release notes, unless you prefer otherwise.

## Update notices

OKSnap can tell you about a&nbsp;new version. The check is off until you turn it on.
When it is on, OKSnap downloads `OKSnap.update` from the latest GitHub release once a&nbsp;week.
The file holds the version, size and SHA-256 of `OKSnap.exe` and an ECDSA P-256 signature.
The signing key is kept outside GitHub, so a&nbsp;compromised GitHub account or a&nbsp;replaced release file cannot produce&nbsp;a&nbsp;notice.
Before signing, the author checks that the executable was built by the release workflow from the tagged commit (build provenance&nbsp;attestation).

Key fingerprints (the first 8 bytes of the SHA-256 of the public key):

- main key (id 1): `d440b15d24d70a8d`
- backup key (id 2), kept offline for a key change: `bf7e028a1e0db471`

OKSnap never downloads or runs a&nbsp;new version by itself.
A&nbsp;notice only opens the release page. To make sure a&nbsp;downloaded file is the signed one, check it as described in [Verifying a download](#verifying-a-download).
Someone who blocks the check, or serves an older signed file, can only delay the notice.

## Verifying a download

Every release has a&nbsp;`.sha256` file with the hash of `OKSnap.exe`. Check it in a&nbsp;command&nbsp;prompt:

```
certutil -hashfile OKSnap.exe SHA256
```

The `.sha256` file sits in the same release as the executable, so it only protects against a&nbsp;damaged download.
From OKSnap 0.1.2 on, you can also check the signature with the copy of OKSnap you already have.
Put the downloaded `OKSnap.exe` and `OKSnap.update` from the same release into one folder and run the old copy in PowerShell:

```
& "C:\Tools\OKSnap\OKSnap.exe" --verify-update "$HOME\Downloads\OKSnap-new" | Out-Host
```

It reports whether the signature is valid and whether `OKSnap.exe` matches it (exit code 0).
The file must be named exactly `OKSnap.exe`. If it is missing, only the signature is checked (exit code&nbsp;4).
Use the old copy, not the downloaded one: a&nbsp;tampered program could report anything.

Download OKSnap only from [GitHub releases](https://github.com/ffscz/oksnap/releases) or through winget.
