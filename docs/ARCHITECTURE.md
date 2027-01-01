# Architecture

## Boot flow

What happens from power-on until Android is up. The hooks live in a Magisk `init_boot` overlay; the passphrase is typed on-screen and flows to `cryptsetup` via stdin. Any wrong passphrase or error loops back to the keyboard — it never falls through to an unencrypted mount (**fail-closed**).

```mermaid
flowchart TD
    A["Power on"] --> B["init_boot<br/>Magisk + luks-fde overlay"]
    B --> C["on init — luks-boot.sh bind<br/>swaps in the LUKS fstab<br/>(data/cache → mappers, drop dm-default-key, keep FBE)"]
    C --> D["on post-fs — luks-boot.sh prompt"]
    D --> E["luksui<br/>on-screen passphrase keyboard"]
    E -- "passphrase via stdin" --> F{"cryptsetup luksOpen<br/>userdata + cache"}
    F -- "wrong / error — fail-closed" --> E
    F -- "OK" --> G["dm-crypt mappers<br/>droot + dcache"]
    G --> H["late-fs mounts<br/>/data + /cache as f2fs"]
    H --> I["Android boots<br/>FBE runs inside /data"]
```

## Encryption layers (LUKS *under* FBE)

A file is encrypted twice: first by Android's FBE (per-file keys bound to the TEE), then the whole block device is encrypted again by LUKS with **your** boot passphrase. Offline, the raw partition is an opaque LUKS blob with no key on the device — nothing mounts without the passphrase.

```mermaid
flowchart TB
    A["App reads / writes a file"] --> B["FBE — per-file keys, TEE-bound<br/>(Android's own layer)"]
    B --> C["f2fs filesystem"]
    C --> D["LUKS2 / dm-crypt<br/>AES-256-XTS + Argon2id<br/>unlocked by your boot passphrase<br/>(our layer — replaces dm-default-key)"]
    D --> E[("raw partition: userdata / cache<br/>encrypted blob at rest")]
```

- **Powered off / seized cold →** LUKS protects everything (your passphrase; no key on device).
- **Powered on and unlocked →** the lockscreen + FBE (TEE keys) take over.

## What's in the init_boot overlay

```mermaid
flowchart LR
    RC["init.luks.rc<br/>on init → bind<br/>on post-fs → prompt"]
    SH["luks-boot.sh<br/>(bind + prompt, fail-closed)"]
    FMT["luks-format.sh<br/>(one-shot destructive converter)"]
    UI["luksui<br/>(DRM keyboard + evdev touch)"]
    CS["cryptsetup<br/>(static: musl + OpenSSL)"]
    FS["fstab.&lt;hw&gt;.luks<br/>(data/cache → mappers)"]
    RC --> SH --> UI
    SH --> CS
    SH --> FS
    FMT --> UI
    FMT --> CS
```
