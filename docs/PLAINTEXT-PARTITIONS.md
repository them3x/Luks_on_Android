# LUKS on Android: the plaintext partitions nobody talks about

Full-disk encryption on Android with LUKS2 only encrypts `/data` (`userdata`)
and `/cache` — with Android's FBE layered on top. But a modern Unisoc device has
dozens of partitions, and several stay in **plaintext**: they are read before
the passphrase, or never encrypted at all. This note maps them on the
**realme Note 60x (RMX3938, Unisoc Tiger T612, ums9230_latte, Android 16, eMMC,
A/B)** and ships a Magisk module that closes the main leak.

## 1. The partition map

77 partitions total. The ones that matter for privacy:

| Partition | Size | Holds | Encrypted? |
|---|---|---|---|
| `userdata` (`/data`) | 49 GB | user/app data | ✅ LUKS2 + FBE |
| `cache` (`/cache`) | 64 MB | cache | ✅ LUKS2 |
| `metadata` | 64 MB | FBE keys **wrapped by the TEE** + flags | plaintext (key is HW-wrapped) |
| `blackbox` | 200 MB | **runtime logs (ylog / unisoc-stability / uniview) + ramdumps** | ❌ plaintext |
| `sysdumpdb` | 10 MB | kernel-panic crash report | ❌ plaintext |
| `persist` | 2 MB | WiFi/BT MAC, sensor calibration | ❌ plaintext (read early) |
| `prodnv` | 64 MB | product NV / calibration | ❌ plaintext (read by u-boot at offline charge) |
| `opporeserve` / `oplusreserve*` | ~168 MB | vendor reserved (empty / logs) | ❌ plaintext |
| `super` | 7.6 GB | OS (system/vendor/product/odm/system_ext) | read-only + dm-verity |
| boot/radio chain | — | splloader/u-boot/boot/vbmeta/modem/NV… | plaintext by necessity |

How to tell what is LUKS (root shell):

```sh
# a LUKS2 header starts with the magic "LUKS" (\xba\xbe)
for p in userdata cache metadata blackbox sysdumpdb; do
  printf '%s: ' "$p"; dd if=/dev/block/by-name/$p bs=1 count=6 2>/dev/null | od -c | head -1
done
getprop ro.crypto.type     # "file" => FBE layered on top
mount | grep -w /data       # the LUKS mapper shows up as dm-XX
```

The real target here is **`blackbox`**: an f2fs partition where Unisoc log
daemons (`ylog`, `uniStabService`, `uniview`) continuously write **plaintext**
system logs. It even contained a 64-byte `metadata_debug/metadata_key` blob (an
FBE key — TEE-wrapped, but sitting in plaintext on the partition).

## 2. Fix — the `noblackboxlog` Magisk module

Two layers (module source under `modules/noblackboxlog/`):

1. **Disable the loggers at the source.** `uniview` has a persistent prop
   (`persist.sys.unievent.enabled=0`); `ylog` and `uniStabService` are stopped on
   boot. `cplog` / `slogmodem` are **kept** — they write under `/data`, already
   LUKS.
2. **Redirect the whole `/blackbox` into LUKS.** A `bind mount` of a directory on
   `/data` (the LUKS mapper) over `/blackbox`. Anything written to `/blackbox`
   afterwards — root or a brand-new subdir created by any program — lands
   **encrypted** at rest; nothing touches the plaintext partition.

### Why bind-to-LUKS and not tmpfs

tmpfs (volatile RAM) works too, but leaves the data resident in RAM for the whole
uptime. Binding into LUKS moves it out to encrypted flash and persists it
encrypted at rest. (Note: while the device is running, the LUKS master key is in
RAM anyway, so neither option beats a true cold-boot attacker — this is a
threat-model choice.)

### The SELinux catch

`bind`/`chcon` with the `blackbox_file` label fails with an AVC `associate`
denial until you inject the policy. The module ships `sepolicy.rule`:

```
allow blackbox_file blackbox_file filesystem associate
allow magisk blackbox_file dir mounton
allow magisk blackbox_file dir { relabelto relabelfrom }
allow magisk system_data_file dir relabelfrom
```

### Proof

```sh
echo TEST > /blackbox/file_at_root
mkdir -p /blackbox/any_new_dir && echo TEST2 > /blackbox/any_new_dir/x
stat -c %d /blackbox ; stat -c %d /data/blackbox_all          # same device = LUKS
dd if=/dev/block/by-name/blackbox bs=1M 2>/dev/null | strings | grep TEST   # nothing
```

Validated across two real reboots: the whole `/blackbox` is served from the LUKS
mapper, loggers stay stopped, the physical partition does not refill.

### Boot detail

`/blackbox` is mounted at first stage from the physical partition; the bind only
happens at `post-fs-data` (after LUKS `/data` is open). The script wipes the
physical residue (`rm -rf /blackbox/*`, including the first-stage
`metadata_debug`) **before** the bind. A few-second early-boot window exists
where a logger may start before being stopped — hence the wipe + bind.
Idempotent via `stat -c %d`.

## 3. Kernel panic / sysdump — why we did NOT patch u-boot

On this device the panic ramdump does **not** leak user RAM in plaintext:

- The **minidump** (RAM fragments) goes to `/data/vendor/minidump/…` = **LUKS**.
- `sysdumpdb` (plaintext) only gets crash **metadata**: kernel version, panic
  reason, KASLR offsets, maybe the name of the hung process.
- **u-boot** writes `sysdumpdb` on the next boot (strings `sysdumpdb_write` /
  `dump_report.txt` inside the u-boot partition), **before the passphrase** — so
  a boot-time wipe is useless against someone reading the eMMC powered off.
- **But** u-boot only has something to write if the kernel *staged* a dump at
  panic, and the kernel sysdump is **off** (`sysdump_status=0`, via
  `persist.vendor.sysdump=off`). So a panic while the device is **running**
  captures nothing → `sysdumpdb` stays empty.
- The only hole: a panic during the early-boot window (sysdump defaults on via
  `sysdump_re_flag=1` baked in u-boot). But at that moment **no user app is
  running**, so all that could leak is a system/kernel thread name + a KASLR
  offset of an already-dead boot (useless). Privacy-zero.

Closing that hole for good would require editing **u-boot**
(`sysdump_re_flag=1→0`) — the single highest brick-risk edit on the platform
(recovery only via BootROM), for almost no gain. **Decision: don't.** Patching
the Linux dtb's `reserved-memory` would not help either, because u-boot keys off
its own baked-in args, not the Linux device tree.

The module simply **re-asserts** sysdump off at boot
(`persist.vendor.sysdump=off`, `vendor.debug.sysdump.enabled=false`,
`echo off > /proc/sprd_sysdump`).

## 4. Install

```sh
cp -a modules/noblackboxlog /data/adb/modules/noblackboxlog
chmod 0755 /data/adb/modules/noblackboxlog/*.sh
chmod 0644 /data/adb/modules/noblackboxlog/module.prop \
           /data/adb/modules/noblackboxlog/sepolicy.rule
chown -R 0:0 /data/adb/modules/noblackboxlog
# reboot — /blackbox migrates to LUKS only on the next boot
```

Removing the module + rebooting reverts everything.

## 5. Limits

- `persist` / `prodnv` cannot be encrypted (read before the passphrase, including
  by u-boot during offline charging while the device is off).
- `metadata_debug` is plaintext between first stage and the `post-fs-data` wipe —
  but it is only the TEE-wrapped FBE key (useless without the hardware).
- DRM/Widevine and device identifiers are a separate topic, not covered here.
