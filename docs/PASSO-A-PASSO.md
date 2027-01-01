<div align="center">

[![English](https://img.shields.io/badge/lang-English-lightgrey?style=for-the-badge)](STEP-BY-STEP.md)
[![Português](https://img.shields.io/badge/lang-Portugu%C3%AAs-2188ff?style=for-the-badge)](PASSO-A-PASSO.md)

</div>

# Passo a passo

Como refazer tudo do zero. Legenda: **⚠️ = específico do aparelho** (re-medir em outro hardware); **🔧 = genérico** (vale em qualquer lugar).

> Testado de ponta a ponta num **realme Note 60x (RMX3938)**, Unisoc `ums9230_latte` (Tiger T612), Android 16, slot `_a`. Todo o desenvolvimento e os testes no aparelho foram feitos com o **Claude Opus 4.8**.

## 0. O que você ganha
`/data` e `/cache` cifrados com **LUKS2** (AES-256-XTS + Argon2id), desbloqueados por uma senha digitada num **teclado próprio no boot**, com o **FBE do Android por cima** (LUKS *embaixo* do FBE). Sem recompilar kernel; sem mexer em `vbmeta`/`verity`/`super`/cadeia de boot. Fail-closed.

## 1. Pré-requisitos ⚠️
- Bootloader destravado, root (Magisk) e o slot ativo conhecido.
- Uma forma de recuperar no nível mais baixo. Este SoC **não tem fastboot** → recuperação é **só por BROM** (`spd_dump`). **Faça dump de todas as partições e guarde um `init_boot` bom antes de tocar em qualquer coisa.**
- O kernel já tem que trazer dm-crypt + aes-xts + argon2 (confira `/proc/crypto`). 🔧 Neste aparelho o kernel de fábrica já tinha — sem recompilar.
- Saiba do seu device: nomes de partição (`/dev/block/by-name/{userdata,cache}`), caminho do fstab (`/vendor/etc/fstab.<hw>`), painel/topologia DRM, nó evdev do touch + faixas, e o tamanho da partição `init_boot`.

## 2. Compilar os binários 🔧
Veja [BUILD.md](BUILD.md). Você precisa de:
- `cryptsetup` — **estático** (musl + OpenSSL, Argon2 embutido). Bionic/NDK quebra em libgpg-error/libdevmapper; musl funciona.
- `luksui` — o teclado de boot (`src/luksui.c` + `ui.c`), estático. ⚠️ Calibrado pro painel (DRM page-flip; no `sprd_drm`/JD9365 um `SETCRTC` sozinho **não** mostra — precisa de PAGE_FLIP ou commit atômico) e pras faixas do touch. Re-meça em outro hardware com as sondas em `src/tools/`.
- `mkloop` — só pros auto-testes de container (opcional).

## 3. Preparar os arquivos do overlay
- `overlay.d/init.luks.rc` — adiciona `on init → luks-boot.sh bind` e `on post-fs → luks-boot.sh prompt`.
- `overlay.d/sbin/luks-boot.sh` — o hook de boot (gated por marcador, fail-closed).
- `overlay.d/sbin/luks-format.sh` — o conversor destrutivo.
- `fstab/fstab.<hw>.luks` ⚠️ — cópia do fstab **do seu** aparelho com:
  - fonte do `/data` → `/dev/block/mapper/droot`, do `/cache` → `/dev/block/mapper/dcache` (os nomes são livres),
  - as duas linhas marcadas `latemount`,
  - **mantenha** `fileencryption=...` (FBE),
  - **remova** `keydirectory=.../metadata_encryption` (isso é o `dm-default-key`),
  - deixe `/metadata` intacto (é `first_stage_mount`, fica em claro).

## 4. Patchar o init_boot 🔧
No aparelho com `magiskboot`:
1. `unpack` do `init_boot` **limpo já patchado pelo Magisk** (preserve `overlay.d/sbin/{magisk.xz,init-ld.xz}`).
2. Adicione nossos arquivos no cpio do ramdisk: o `init.luks.rc`, os dois scripts, os binários `luksui`/`cryptsetup`, e o fstab `.luks`, sob `overlay.d/`.
3. `repack`. **Tem** que caber no tamanho da partição `init_boot`. ⚠️ (8 MiB neste aparelho.)
4. **Confira o sha256 de cada arquivo embarcado** na imagem repackada, depois `dd` pra `init_boot_<slot>` e leia de volta pra confirmar.

## 5. Formatar (DESTRUTIVO — apaga /data e /cache) ⚠️ faça com o usuário presente
1. `: > /metadata/luks_do_format; sync` e reinicie.
2. **Boot de format:** digite a senha nova **2x** (criar + confirmar) no teclado. Cifra os dois containers, grava o marcador, reinicia sozinho.
3. **Boot normal:** digite a senha **1x**; abre; o Android sobe do zero (tipo factory reset).

## 6. Depois do format (sempre) 🔧
- O wipe tirou o Magisk → reinstale o app do Magisk, e ponha **Superuser access = "Apps e ADB"** (senão `su` fica "not found" no shell mesmo com o `magiskd` rodando).
- O `cryptsetup` vivia em `/data/local/tmp` → re-envie. Use `--disable-locks` (não há `/run` no Android).
- **Desative o OTA**: `pm disable-user --user 0 <pacotes de update>` ⚠️ (no ColorOS: `com.oppo.ota com.oplus.cota com.oplus.sau com.nearme.romupdate`). Um OTA regrava `init_boot`/`vbmeta` e te tranca pra fora. Ache os seus com `pm list packages | grep -iE 'ota|update|sau'`.

## 7. (Opcional) Subir a memória do Argon2 🔧
Um format no início do boot pode limitar a memória do Argon2 (pouca RAM livre). Com o Android ligado (RAM sobrando), re-derive o keyslot **sem reformatar** (mesma senha, não toca nos dados):
```
cryptsetup luksConvertKey --pbkdf argon2id --pbkdf-memory 262144 --pbkdf-parallel 1 --disable-locks <device>
```
Rode nos dois (`userdata` e `cache`); confirme com `luksDump` (`Memory: 262144`).

## 8. Verificar 🔧
- `blkid /dev/block/by-name/{userdata,cache}` → `TYPE="crypt_LUKS"`.
- `mount` → `/data` no mapper `droot`, `/cache` no `dcache`, f2fs.
- `cryptsetup luksDump --disable-locks <device>` → `Version: 2`, `aes-xts-plain64`, key 512, `argon2id`, setor 4096.

## 9. Regra da senha
Nunca guarde a senha em lugar nenhum (código/disco/logs/backups). No format o usuário digita 2x no `luksui` (só stdin); diagnósticos nunca logam a senha nem o tamanho. Não há backdoor — esqueceu, perdeu os dados. LUKS não tem anti-bruteforce de hardware, então use uma senha forte.
