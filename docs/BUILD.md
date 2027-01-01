# Build

All native code is **statically linked** so it runs in early init, before `/data`/`/system` are fully up. A **musl** aarch64 cross-toolchain is the reliable path — Bionic/NDK broke on `libgpg-error`/`libdevmapper` while building cryptsetup.

## Toolchain
Get an aarch64 musl cross-compiler (e.g. an `aarch64-linux-musl-cross` pack). Everything below uses `aarch64-linux-musl-gcc`.

## cryptsetup (static)
- Version built and proven: **cryptsetup 2.7.5**, crypto backend **OpenSSL 3.5.x** (Argon2 is built into OpenSSL's provider, so no separate libargon2).
- Build OpenSSL static for aarch64-musl first, then cryptsetup `--static` against it, with device-mapper/json-c/popt/util-linux(libuuid,libblkid) as static deps.
- Key `configure` choices: `--enable-static --disable-shared`, `--with-crypto_backend=openssl`, disable external tokens/plugins you don't need.
- Runtime on Android: always pass `--disable-locks` (no `/run`), and the real `userdata` wants 4096-byte sectors and O_DIRECT (native).

> Tip: the exact static dependency set is fiddly. Build each dep static into one sysroot, then point cryptsetup's `configure`/`PKG_CONFIG_PATH` at it.

## luksui (boot keyboard)
Sources: `src/luksui.c`, `src/ui.c`, `src/ui.h`, `src/font8x8_basic.h`. It talks to DRM/KMS and evdev via **raw ioctls** (`<drm/drm.h>`, `<drm/drm_mode.h>`, `<linux/input.h>`) — no libdrm link needed, just the kernel headers.

```
aarch64-linux-musl-gcc -static -O2 -o luksui src/luksui.c src/ui.c -I<kernel-uapi-include>
```

Notes:
- Presents via **double-buffer + PAGE_FLIP** (a plain `SETCRTC` does not scan out on `sprd_drm`/JD9365 — the bootloader logo stays latched). `DIRTYFB` returns `ENOSYS`.
- Reads touch as **evdev multitouch protocol B**: per-slot tracking, register a key on each contact **lift** (tracking_id → -1), seed slots via `EVIOCGMTSLOTS`. Registering on `BTN_TOUCH` alone merges two-finger taps.
- `--timeout 0` waits forever until OK; `--bad` shows the red "wrong passphrase" state; the passphrase is written to **stdout** only.

## mkloop / inj (test helpers, optional)
```
aarch64-linux-musl-gcc -static -O2 -o mkloop src/mkloop.c
aarch64-linux-musl-gcc -static -O2 -o inj    src/inj.c
```
- `mkloop` creates its own `/dev/lfloopN` node from the **real** `major:minor` in `/sys/block/loopN/dev` (on Android the loop minor ≠ the loop number, and the stock `losetup` is broken). Used only for the optional LUKS-container self-tests.
- `inj` injects synthetic `input_event`s for off-screen input tests.

## Diagnostics (`src/tools/`)
`drmprobe.c`, `drmsweep.c`, `drmtest.c` (DRM/KMS presentation probes — use these to find how your panel actually scans out), `touchread.c` (dump evdev ranges/events for your touchscreen), `preview.c`. Build any of them the same way as `mkloop`. Start here when porting to new hardware.
