# Partições em texto claro fora do LUKS (e como resolver)

> Complemento do LUKS2 FDE (ver `ARCHITECTURE.md` / `PASSO-A-PASSO.md`). Aparelho: realme Note 60x
> (RMX3938), Unisoc Tiger T612 (ums9230_latte), Android 16, eMMC, A/B.

## 1. O problema

O FDE com LUKS2 cifra **apenas** `/data` (`userdata`) e `/cache` — e o FBE do
Android roda por cima disso. Mas o eMMC tem 77 partições, e várias ficam em
**texto claro**, lidas antes da senha ou nunca cifradas:

| Partição | Tam | Conteúdo | Cifrada? |
|---|---|---|---|
| `userdata` (`/data`) | 49 GB | dados de usuário/apps | ✅ LUKS2 + FBE |
| `cache` (`/cache`) | 64 MB | cache | ✅ LUKS2 |
| `metadata` | 64 MB | chaves do FBE **embrulhadas pelo TEE** + flags | claro (chave é wrapped por hardware) |
| `blackbox` | 200 MB | **logs runtime (ylog/unisoc-stability/uniview) + ramdumps** | ❌ claro |
| `sysdumpdb` | 10 MB | relatório de crash de kernel panic | ❌ claro |
| `persist` | 2 MB | MAC WiFi/BT, calibração | ❌ claro (lida cedo) |
| `prodnv` | 64 MB | NV de produto/calibração | ❌ claro (uboot lê na carga offline) |
| `opporeserve`/`oplusreserve*` | ~168 MB | reservado Oppo (vazias/logs) | ❌ claro |
| `super` | 7,6 GB | SO (system/vendor/product/odm/system_ext) | read-only + dm-verity |
| cadeia de boot/rádio | — | splloader/uboot/boot/vbmeta/modem/NV… | claro por necessidade |

Como identificar (root):

```sh
# o que é LUKS: o header começa com o magic "LUKS" (\xba\xbe)
for p in userdata cache metadata blackbox sysdumpdb; do
  printf '%s: ' "$p"; dd if=/dev/block/by-name/$p bs=1 count=6 2>/dev/null | od -c | head -1
done
# camada de cifra ativa
getprop ro.crypto.type    # "file" = FBE por cima
mount | grep -w /data     # dm-crypt/LUKS aparece como dm-XX
```

O alvo real de privacidade aqui é o **`blackbox`**: ele é um f2fs montado onde
daemons de log da Unisoc (`ylog`, `uniStabService`, `uniview`) escrevem log de
sistema em texto claro, **continuamente**. Já encontramos ali inclusive um
`metadata_debug/metadata_key` de 64 bytes (uma chave FBE — embrulhada pelo TEE,
mas em claro na partição).

## 2. Solução — módulo Magisk `noblackboxlog`

Duas camadas:

1. **Desligar os loggers na fonte.** `uniview` tem prop persistente
   (`persist.sys.unievent.enabled=0`); `ylog` e `uniStabService` são parados no
   boot (não têm gate persistente). `cplog`/`slogmodem` são **mantidos** — eles
   gravam em `/data/vendor/...`, que já é LUKS.
2. **Redirecionar o `/blackbox` INTEIRO para dentro do LUKS.** Um `bind mount`
   de um diretório em `/data` (que é o dm do LUKS) sobre `/blackbox`. Assim,
   qualquer coisa escrita em `/blackbox` — raiz ou subpasta nova de qualquer
   programa — cai **cifrada** em repouso, e nada toca a partição física em claro.

### Por que bind e não tmpfs

Testamos tmpfs (RAM volátil) primeiro: funciona, mas deixa os dados na RAM
durante todo o uptime (risco teórico de cold-boot — e com o aparelho ligado a
chave-mestra do LUKS já está na RAM de qualquer forma). O bind para o LUKS tira
o dado da RAM para flash cifrada e persiste cifrado em repouso. Escolha de
modelo de ameaça; aqui optamos pelo LUKS.

### A pegadinha do SELinux

O `bind`/`chcon` com o label `blackbox_file` falha com AVC `associate` até
injetar a regra. Por isso o módulo traz `sepolicy.rule`:

```
allow blackbox_file blackbox_file filesystem associate
allow magisk blackbox_file dir mounton
allow magisk blackbox_file dir { relabelto relabelfrom }
allow magisk system_data_file dir relabelfrom
```

### Prova

```sh
echo TESTE > /blackbox/arquivo_na_raiz
mkdir -p /blackbox/pasta_qualquer && echo TESTE2 > /blackbox/pasta_qualquer/x
# mesmo device do /data (LUKS)?
stat -c %d /blackbox ; stat -c %d /data/blackbox_all        # iguais
# a string NÃO está na partição física em claro:
dd if=/dev/block/by-name/blackbox bs=1M 2>/dev/null | strings | grep TESTE   # nada
```

Validado em 2 reboots reais: `/blackbox` inteiro vindo do `dm` do LUKS, loggers
parados, partição física estável sem reencher.

### Detalhe de boot

`/blackbox` monta no first-stage a partir da partição física; o bind só entra no
`post-fs-data` (depois que o `/data`/LUKS abre). O script limpa o resíduo físico
(`rm -rf /blackbox/*`, inclui o `metadata_debug` de first-stage) **antes** do
bind. Há uma janela de segundos no boot em que um logger pode subir antes do
stop — por isso o `rm` + bind. Idempotência por `stat -c %d`.

## 3. Kernel panic / sysdump (por que NÃO editamos o uboot)

O ramdump de panic **não** vaza RAM de usuário em claro neste aparelho:

- O **minidump** (fragmentos de RAM) vai para `/data/vendor/minidump/…` =
  **LUKS**.
- O **`sysdumpdb`** (em claro) recebe só **metadados** do crash: versão do
  kernel, motivo do panic, offsets KASLR, talvez o nome do processo travado.
- Quem grava o `sysdumpdb` no boot é o **uboot** (strings `sysdumpdb_write` /
  `dump_report.txt` no `uboot_a`), **antes da senha** — então limpeza em boot
  não adianta contra leitura com o aparelho desligado.
- **Mas** o uboot só tem o que gravar se o kernel *encenou* um dump no panic, e o
  sysdump do kernel está **desligado** (`sysdump_status=0`, via
  `persist.vendor.sysdump=off`). Logo, panic com o aparelho **ligado** não
  captura nada → `sysdumpdb` permanece zerado.
- Único furo: panic na janela de early-boot (o sysdump nasce ligado por
  `sysdump_re_flag=1` gravado no uboot). Mas nesse instante **não há app de
  usuário rodando** → o que escaparia é nome de processo de sistema + KASLR da
  sessão já morta (inútil). Privacy-zero.

Fechar esse furo de vez exigiria editar o **uboot** (`sysdump_re_flag=1→0`), o
edit de **maior risco de brick** do aparelho (recuperação só por BROM/spd_dump),
em troca de quase nada. **Decisão: não editar.** O dtb era alvo errado — o uboot
usa os próprios args gravados, não o `reserved-memory` do dtb do Linux.

O módulo apenas **reafirma** o sysdump desligado no boot
(`persist.vendor.sysdump=off`, `vendor.debug.sysdump.enabled=false`,
`echo off > /proc/sprd_sysdump`), cobrindo o caso de algo reativá-lo.

## 4. Instalação

Copiar `modules/noblackboxlog/` para `/data/adb/modules/noblackboxlog/` (root), ajustar
permissões e reiniciar:

```sh
cp -a modules/noblackboxlog /data/adb/modules/noblackboxlog
chmod 0755 /data/adb/modules/noblackboxlog/*.sh
chmod 0644 /data/adb/modules/noblackboxlog/module.prop /data/adb/modules/noblackboxlog/sepolicy.rule
chown -R 0:0 /data/adb/modules/noblackboxlog
# reiniciar (o /blackbox só migra para o LUKS no próximo boot)
```

Remover o módulo + reiniciar reverte tudo (loggers voltam, `/blackbox` volta à
partição física).

## 5. Limites

- `persist`/`prodnv` não dá para cifrar (lidas antes da senha, inclusive pelo
  uboot na carga offline com o aparelho desligado).
- `metadata_debug` fica em claro entre o first-stage e o `post-fs-data` limpar —
  mas é só a chave FBE embrulhada pelo TEE (inútil sem o hardware).
- DRM/Widevine e identificadores são outro assunto (não tratados aqui).
