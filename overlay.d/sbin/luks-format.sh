#!/system/bin/sh
# ============================================================================
# CONVERSAO DESTRUTIVA do userdata para LUKS2.  *** APAGA TUDO em /data. ***
# Roda no boot (hook, /data AINDA desmontado), disparado pelo one-shot
# /metadata/luks_do_format (consumido pelo luks-boot.sh ANTES de chamar).
# Pede a senha 2x no luksui (compara; typo = disco perdido). NUNCA grava a senha.
# NUNCA retorna ao boot: ao terminar, cria o marcador e REINICIA; se falhar no
# meio, BLOQUEIA na tela (nao deixa o boot seguir com fstab original -> sem wipe).
# Vars de teste: LB_UDATA LB_MAP LB_MARK LB_DIAG LB_NOREBOOT LB_UI LB_CS.
# ============================================================================
MT="${0%/*}"
CS="${LB_CS:-$MT/cryptsetup}"
UI="${LB_UI:-$MT/luksui}"
UDATA="${LB_UDATA:-/dev/block/by-name/userdata}"
MAP="${LB_MAP:-droot}"
CACHE="${LB_CACHE:-/dev/block/by-name/cache}"
MAPC="${LB_MAPC:-dcache}"
MARK="${LB_MARK:-/metadata/luks_active}"
DIAG="${LB_DIAG:-/metadata/luks_diag.txt}"
LOG=/dev/luks.log
log(){ echo "[luksformat] $*" >> "$DIAG" 2>/dev/null; sync 2>/dev/null; }
screen(){ { echo "$1"; echo "$2"; echo "$3"; } > $LOG 2>/dev/null; }
halt(){ log "BLOQUEADO: $1"; screen "FAIL|$1" "FAIL|data NOT mounted (safe)" "WAIT|recover via adb/BROM"; while :; do "$UI" --log $LOG --bad --timeout 0 >/dev/null 2>>"$DIAG"; done; }
reboot_now(){ sync; if [ -n "$LB_NOREBOOT" ]; then log "NOREBOOT (teste)"; exit 0; fi; /system/bin/reboot || reboot || echo b > /proc/sysrq-trigger; while :; do sleep 60; done; }
# formata+abre+mkfs+fecha um container LUKS (usa $P1 global). $1=dev $2=map $3=rotulo
fmt_one(){
  log "luksFormat $3 ($1) DESTRUTIVO up=$(cut -d' ' -f1 /proc/uptime)"
  printf '%s' "$P1" | "$CS" luksFormat --type luks2 --cipher aes-xts-plain64 --key-size 512 \
    --pbkdf argon2id --pbkdf-memory 262144 --pbkdf-parallel 1 --sector-size 4096 \
    --disable-locks -q "$1" - 2>>"$DIAG" || { P1=""; halt "luksFormat $3 falhou"; }
  printf '%s' "$P1" | "$CS" luksOpen --disable-locks --allow-discards "$1" "$2" - 2>>"$DIAG" || { P1=""; halt "luksOpen $3 falhou"; }
  i=0; while [ ! -e /dev/block/mapper/$2 ] && [ $i -lt 100 ]; do sleep 0.05; i=$((i+1)); done
  D2=/dev/block/mapper/$2; [ -e "$D2" ] || { P1=""; halt "mapper $3 ausente"; }
  /system/bin/make_f2fs -g android -O encrypt,verity,casefold -C utf8 "$D2" 2>>"$DIAG" \
    || /system/bin/make_f2fs -g android "$D2" 2>>"$DIAG" || { P1=""; halt "make_f2fs $3 falhou"; }
  "$CS" luksClose --disable-locks "$2" 2>>"$DIAG"
  log "$3 convertido OK"
}

# reforco: desmonta /cache e /data (o bind ja deixou ambos latemount, mas garante)
if [ -z "$LB_NODATACHK" ]; then
  umount /cache 2>/dev/null; umount /data 2>/dev/null
  mount | grep -qE " /data | /cache " && halt "/data ou /cache ainda montado; abort"
fi

# ---- senha 2x ate baterem (antes de tocar no disco) ----
bad=""
while :; do
  screen "INFO|CREATE encryption passphrase" "OK|this ERASES all data on /data" "WAIT|type new passphrase, tap OK"
  [ -n "$bad" ] && screen "FAIL|mismatch, start again" "OK|this ERASES all data" "WAIT|type new passphrase, tap OK"
  P1=$("$UI" --log $LOG $bad --timeout 0); r=$?; [ $r -ne 0 ] && { bad="--bad"; continue; }
  screen "INFO|confirm passphrase" "OK|type the SAME again" "WAIT|tap OK"
  P2=$("$UI" --log $LOG --timeout 0); r=$?; [ $r -ne 0 ] && { bad="--bad"; continue; }
  [ -n "$P1" ] && [ "$P1" = "$P2" ] && break
  bad="--bad"
done
P2=""
screen "INFO|encrypting userdata + cache..." "OK|do not power off" "WAIT|this wipes /data and /cache"

# A PARTIR DAQUI o disco muda: qualquer falha => halt (NUNCA deixa o boot seguir)
fmt_one "$UDATA" "$MAP"  userdata
fmt_one "$CACHE" "$MAPC" cache
P1=""
# marcador: a partir daqui o proximo boot entra em modo LUKS
: > "$MARK" 2>/dev/null; sync
log "OK: userdata + cache convertidos p/ LUKS2 + f2fs vazio. Marcador criado. Reiniciando."
reboot_now
