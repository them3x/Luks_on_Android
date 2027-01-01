<div align="center">

[![English](https://img.shields.io/badge/lang-English-2188ff?style=for-the-badge)](README.md)
[![Português](https://img.shields.io/badge/lang-Portugu%C3%AAs-lightgrey?style=for-the-badge)](README.pt.md)

</div>

# android-luks-fde

Encrypts a **stock Android** device's `/data` and `/cache` with **LUKS2** (AES-256-XTS + Argon2id), unlocked by a **passphrase typed on a boot-time on-screen keyboard** — while keeping Android's own File-Based Encryption (FBE) layered on top.

Everything is done from a **Magisk `init_boot` overlay**: no kernel recompilation, and no changes to `vbmeta`, `dm-verity`, `super`, or the boot chain. The LUKS containers replace Android's `dm-default-key` metadata encryption and sit *underneath* FBE, so the TEE-bound per-file keys are preserved.

<div align="center">
  <a href="docs/ARCHITECTURE.md"><img src="docs/architecture.png" alt="Architecture: boot flow and encryption layers" width="840"></a>
</div>

## Features

- **Self-contained boot UI (`luksui`)** — a full QWERTY keyboard rendered via DRM page-flip, with multitouch input read straight from evdev. No compositor, no framebuffer console, no recovery.
- **Statically-linked `cryptsetup`** (musl + OpenSSL, Argon2 built in) running in early init.
- **Fail-closed** — a wrong passphrase never boots; any error blocks on screen instead of falling through to an unencrypted state.
- **One prompt per boot**, and it only re-asks when the passphrase is wrong (loops until correct).
- **Destructive in-place converter** — formats and encrypts `/data` + `/cache`, then reboots into the unlock flow.

## How it works

1. A Magisk overlay injects an `init.rc` with two hooks: `bind` (on `init`) and `prompt` (on `post-fs`).
2. `bind` swaps in an fstab that points `/data` and `/cache` at LUKS device-mapper targets and drops `keydirectory=` (metadata encryption), while **keeping** `fileencryption=` (FBE).
3. `prompt` shows `luksui`, reads the passphrase, `cryptsetup luksOpen`s both containers, and lets `late-fs` mount them.
4. FBE still runs *inside* the LUKS-backed `/data`, so per-file keys stay bound to the TEE.

## Documentation

- [Architecture](docs/ARCHITECTURE.md) — boot flow and the encryption-layer diagrams.
- [Step-by-step](docs/STEP-BY-STEP.md) — reproduce the whole thing from scratch (device-specific items flagged).
- [Build](docs/BUILD.md) — how the static `cryptsetup` and `luksui` are compiled.

## Status

Working end-to-end on a **realme Note 60x (RMX3938)** — Unisoc `ums9230_latte` (Tiger T612), Android 16.

All development and on-device testing was done with **Claude Opus 4.8**.

## ⚠️ Porting / safety

This is **device-specific by nature**. Partition names, panel & DRM topology, touch coordinate ranges, `init_boot` size and the fstab all differ per device — read the porting notes before flashing anything on other hardware.

- There is **no fastboot** on this SoC: recovery is **BROM-only** (`spd_dump`). Keep factory images and a known-good `init_boot` before you start.
- **Disable OTA.** A system update will re-flash `init_boot`/`vbmeta` and lock you out of the LUKS volume.
- The passphrase is **never stored** anywhere. If you forget it, the data is gone — there is no backdoor.

## License

Licensed under the **GNU General Public License v3.0** — see [LICENSE](LICENSE).

## Disclaimer

For research and personal use. Flashing boot images and encrypting a live device can brick it or destroy data. You do this at your own risk.
