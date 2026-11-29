# Security policy

## Supported versions

Security fixes are made for the latest release only.
Please update to the [latest release](https://github.com/ffscz/oksnap/releases/latest) before reporting.

## Reporting a vulnerability

Please do not report security problems in public issues or discussions.

Report them privately through GitHub:
[Report a vulnerability](https://github.com/ffscz/oksnap/security/advisories/new).

Please include the OKSnap version, your Windows version and the steps to reproduce.
You will get an answer within a week. When the problem is confirmed, a fixed release is published
and you are credited in the release notes, unless you prefer otherwise.

## Verifying a download

Every release has a `.sha256` file with the hash of `OKSnap.exe`. Check it in a command prompt:

```
certutil -hashfile OKSnap.exe SHA256
```

Download OKSnap only from [GitHub releases](https://github.com/ffscz/oksnap/releases) or through winget.
