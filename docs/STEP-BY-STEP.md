<div align="center">

[![English](https://img.shields.io/badge/lang-English-2188ff?style=for-the-badge)](STEP-BY-STEP.md)
[![Português](https://img.shields.io/badge/lang-Portugu%C3%AAs-lightgrey?style=for-the-badge)](PASSO-A-PASSO.md)

</div>

# Step-by-step

How to reproduce the whole thing from scratch. Legend: **⚠️ = device-specific** (re-measure on other hardware); **🔧 = generic** (applies anywhere).

> Tested end-to-end on a **realme Note 60x (RMX3938)**, Unisoc `ums9230_latte` (Tiger T612), Android 16, slot `_a`. All development and on-device testing was done with **Claude Opus 4.8**.

## 0. What you get
`/data` and `/cache` encrypted with **LUKS2** (AES-256-XTS + Argon2id), unlocked by a passphrase typed on a **boot-time on-screen keyboard**, with Android's **FBE kept on top** (LUKS *under* FBE). No kernel recompile; no `vbmeta`/`verity`/`super`/boot-chain changes. Fail-closed.

## 1. Prerequisites ⚠️
- Unlocked bootloader, root (Magisk), and a known active slot.
- A way to recover at the lowest level. This SoC has **no fastboot** → recovery is **BROM only** (`spd_dump`). **Dump all partitions and keep a known-good `init_boot` before you touch anything.**
- Kernel must already provide dm-crypt + aes-xts + argon2 (check `/proc/crypto`). 🔧 On this device the stock kernel had them — no recompile.
- Know your device's: partition names (`/dev/block/by-name/{userdata,cache}`), fstab path (`/vendor/etc/fstab.<hw>`), panel/DRM topology, touch evdev node + ranges, and `init_boot` partition size.

## 2. Build the binaries 🔧
See [BUILD.md](BUILD.md). You need:
- `cryptsetup` — **statically linked** (musl + OpenSSL, Argon2 built in). Bionic/NDK fails on libgpg-error/libdevmapper; musl works.
- `luksui` — the boot keyboard (`src/luksui.c` + `ui.c`), static. ⚠️ Calibrated for the panel (DRM page-flip; on `sprd_drm`/JD9365 a plain `SETCRTC` does **not** present — you need PAGE_FLIP or an atomic commit) and for the touch ranges. Re-measure on other hardware with the `src/tools/` probes.
- `mkloop` — only needed for the optional container self-tests.

## 3. Prepare the overlay files
- `overlay.d/init.luks.rc` — adds `on init → luks-boot.sh bind` and `on post-fs → luks-boot.sh prompt`.
- `overlay.d/sbin/luks-boot.sh` — the boot hook (marker-gated, fail-closed).
- `overlay.d/sbin/luks-format.sh` — the destructive converter.
- `fstab/fstab.<hw>.luks` ⚠️ — a copy of **your** device's fstab with:
  - `/data` source → `/dev/block/mapper/droot`, `/cache` source → `/dev/block/mapper/dcache` (names are arbitrary),
  - both lines marked `latemount`,
  - **keep** `fileencryption=...` (FBE),
  - **remove** `keydirectory=.../metadata_encryption` (that's `dm-default-key`),
  - leave `/metadata` untouched (it is `first_stage_mount`, stays plaintext).

## 4. Patch init_boot 🔧
On-device with `magiskboot`:
1. `unpack` the **clean Magisk-patched** `init_boot` (keep `overlay.d/sbin/{magisk.xz,init-ld.xz}`).
2. Add our files into the ramdisk cpio: the `init.luks.rc`, the two scripts, the `luksui`/`cryptsetup` binaries, and the `.luks` fstab, under `overlay.d/`.
3. `repack`. It **must** fit the `init_boot` partition size. ⚠️ (8 MiB on this device.)
4. **Verify the sha256 of every embedded file** in the repacked image, then `dd` it to `init_boot_<slot>` and read it back to confirm.

## 5. Format (DESTRUCTIVE — wipes /data and /cache) ⚠️ do it with the user present
1. `: > /metadata/luks_do_format; sync` then reboot.
2. **Format boot:** type the new passphrase **twice** (create + confirm) on the keyboard. It encrypts both containers, writes the marker, reboots itself.
3. **Normal boot:** type the passphrase **once**; it opens; Android comes up fresh (like a factory reset).

## 6. After the format (always) 🔧
- The wipe removed Magisk → reinstall the Magisk app, and set **Superuser access = "Apps and ADB"** (otherwise `su` is "not found" in the shell even though `magiskd` runs).
- `cryptsetup` lived in `/data/local/tmp` → re-push it. Use `--disable-locks` (there's no `/run` on Android).
- **Disable OTA**: `pm disable-user --user 0 <updater packages>` ⚠️ (on ColorOS: `com.oppo.ota com.oplus.cota com.oplus.sau com.nearme.romupdate`). An OTA would re-flash `init_boot`/`vbmeta` and lock you out. Find yours with `pm list packages | grep -iE 'ota|update|sau'`.

## 7. (Optional) Raise Argon2 memory 🔧
A format run at early boot may cap Argon2's memory (little free RAM). With Android fully up (RAM free), re-derive the keyslot **without reformatting** (same passphrase, no data touched):
```
cryptsetup luksConvertKey --pbkdf argon2id --pbkdf-memory 262144 --pbkdf-parallel 1 --disable-locks <device>
```
Run on both `userdata` and `cache`; confirm with `luksDump` (`Memory: 262144`).

## 8. Verify 🔧
- `blkid /dev/block/by-name/{userdata,cache}` → `TYPE="crypt_LUKS"`.
- `mount` → `/data` on mapper `droot`, `/cache` on `dcache`, f2fs.
- `cryptsetup luksDump --disable-locks <device>` → `Version: 2`, `aes-xts-plain64`, key 512, `argon2id`, sector 4096.

## 9. Passphrase rule
Never store the passphrase anywhere (code/disk/logs/backups). At format the user types it twice into `luksui` (stdin only); diagnostics never log it or its length. There is no backdoor — forget it and the data is gone. LUKS has no hardware anti-bruteforce, so use a strong passphrase.
