#!/system/bin/sh
# ============================================================================
# Hook de boot de PRODUCAO do LUKS-FDE (rmx3938 / ums9230_latte).
# init.luks.rc chama 2x:
#   luks-boot.sh bind     <- on init    (ANTES do vold ~2.82s: troca o fstab)
#   luks-boot.sh prompt   <- on post-fs (ANTES do mount_all --late: pede senha e abre)
#
# "Modo LUKS" ativo quando: marcador /metadata/luks_active existe OU isLuks(userdata)==0.
# Inerte SO quando marcador ausente E isLuks!=0 (pre-format -> boot normal).
# Fail-closed: nunca deixa o boot seguir com o fstab ORIGINAL (tem formattable)
# quando em modo LUKS -> sem wipe acidental. Erro no bind (cedo, sem tela) = log+exit;
# o prompt (com tela) e quem BLOQUEIA visivelmente.
# Flags one-shot (consumidas): /metadata/luks_do_format, /metadata/luks_bindtest.
# Override de teste: /metadata/luks_arm + /metadata/luks_test (so se NAO-LUKS).
# Vars overridaveis p/ teste: LB_UDATA LB_MAP LB_FSTAB LB_MARK LB_DIAG LB_NOREBOOT.
# ============================================================================
MT="${0%/*}"
DIAG="${LB_DIAG:-/metadata/luks_diag.txt}"
MARK="${LB_MARK:-/metadata/luks_active}"
FSTAB="${LB_FSTAB:-/vendor/etc/fstab.ums9230_latte}"
NEWFSTAB="$MT/fstab.luks"
BINDLOG=/dev/luks_boot.log
LOG=/dev/luks.log
CS="${LB_CS:-$MT/cryptsetup}"
UI="${LB_UI:-$MT/luksui}"
MAP="${LB_MAP:-droot}"
UDATA="${LB_UDATA:-/dev/block/by-name/userdata}"
MAPC="${LB_MAPC:-dcache}"
CACHE="${LB_CACHE:-/dev/block/by-name/cache}"
lg(){ echo "[luksboot/$1] $2" >> "$DIAG" 2>/dev/null; echo "[luksboot/$1] $2" >> "$BINDLOG" 2>/dev/null; sync 2>/dev/null; }

# espera o no do userdata (ueventd) ANTES de decidir o gate
i=0; while [ ! -e "$UDATA" ] && [ $i -lt 100 ]; do sleep 0.05; i=$((i+1)); done
"$CS" isLuks --disable-locks "$UDATA" 2>/dev/null; ISL=$?     # 0=LUKS 1=nao 4=inexistente
ACTIVE=0; { [ -e "$MARK" ] || [ $ISL -eq 0 ]; } && ACTIVE=1

case "$1" in
  bind)
    # --- boot de FORMAT: bind o fstab.luks p/ /cache virar latemount e NAO montar
    #     cedo (senao o format aborta por /cache montado). /data ja e latemount.
    #     Sources ainda by-name no format; quem formata usa by-name e reinicia antes do late-fs. ---
    if [ -e /metadata/luks_do_format ]; then
      if [ -f "$NEWFSTAB" ]; then
        chcon u:object_r:vendor_configs_file:s0 "$NEWFSTAB" 2>/dev/null
        mount -o bind "$NEWFSTAB" "$FSTAB" 2>>"$DIAG" && lg bind "format-boot: fstab.luks bound (cache latemount)" || lg bind "format-boot: bind falhou"
      fi
      exit 0
    fi
    # --- bind-test one-shot: prova so a PROPAGACAO do bind (fstab de TESTE), sem modo LUKS ---
    if [ -e /metadata/luks_bindtest ]; then
      rm -f /metadata/luks_bindtest; sync
      if [ -f /metadata/luks_bindtest_fstab ]; then
        chcon u:object_r:vendor_configs_file:s0 /metadata/luks_bindtest_fstab 2>/dev/null
        mount -o bind /metadata/luks_bindtest_fstab "$FSTAB" 2>>"$DIAG" && lg bind "BINDTEST ok (fstab de teste) up=$(cut -d' ' -f1 /proc/uptime)" || lg bind "BINDTEST bind falhou"
      fi
      exit 0
    fi
    [ $ACTIVE -eq 1 ] || { lg bind "inerte (marcador ausente e isLuks=$ISL)"; exit 0; }
    # modo LUKS: confirma LUKS e troca o fstab. Erro = log+exit (prompt bloqueia na tela).
    if [ $ISL -ne 0 ]; then lg bind "ATIVO mas isLuks=$ISL; NAO toco no fstab (prompt vai bloquear)"; exit 0; fi
    [ -f "$NEWFSTAB" ] || { lg bind "sem $NEWFSTAB"; exit 0; }
    chcon u:object_r:vendor_configs_file:s0 "$NEWFSTAB" 2>/dev/null
    mount -o bind "$NEWFSTAB" "$FSTAB" 2>>"$DIAG" || { lg bind "bind falhou"; exit 0; }
    { grep -q "/dev/block/mapper/$MAP" "$FSTAB" && grep -q "/dev/block/mapper/$MAPC" "$FSTAB"; } && lg bind "bind ok (data+cache) up=$(cut -d' ' -f1 /proc/uptime)" || lg bind "fstab sem mapper(s) pos-bind"
    ;;

  prompt)
    [ -n "$LB_DIAG" ] && : || cp "$BINDLOG" /metadata/luks_boot_bind.log 2>/dev/null   # salva log do bind
    # --- format one-shot ---
    if [ -e /metadata/luks_do_format ]; then
      rm -f /metadata/luks_do_format; sync
      lg prompt "-> luks-format.sh"
      "$MT/luks-format.sh"; exit 0
    fi
    # --- override de teste (so enquanto NAO-LUKS) ---
    if [ $ISL -ne 0 ] && [ -e /metadata/luks_arm ] && [ -f /metadata/luks_test ]; then
      rm -f /metadata/luks_arm; sync
      cp /metadata/luks_test "$MT/luks_test" 2>/dev/null; chmod 755 "$MT/luks_test"
      lg prompt "-> override /metadata/luks_test"; "$MT/luks_test"; exit 0
    fi
    [ $ACTIVE -eq 1 ] || { lg prompt "inerte"; exit 0; }
    # modo LUKS: o bind TEM que ter pego; senao BLOQUEIA na tela (nao deixa montar fstab original)
    if ! { grep -q "/dev/block/mapper/$MAP" "$FSTAB" && grep -q "/dev/block/mapper/$MAPC" "$FSTAB"; }; then
      { echo "FAIL|fstab bind failed - halted"; echo "FAIL|userdata NOT mounted (safe)"; echo "WAIT|recover via adb/BROM"; } > $LOG 2>/dev/null
      lg prompt "BLOQUEADO: fstab sem mapper"
      while :; do "$UI" --log $LOG --bad --timeout 0 >/dev/null 2>>"$DIAG"; done
    fi
    lg prompt "start up=$(cut -d' ' -f1 /proc/uptime)"
    bad=""
    while :; do
      { echo "INFO|luks-boot  rmx3938"
        echo "OK|userdata is LUKS2-encrypted"
        [ -n "$bad" ] && echo "FAIL|wrong passphrase, try again"
        echo "WAIT|enter passphrase to unlock"
      } > $LOG 2>/dev/null
      PASS=$("$UI" --log $LOG $bad --timeout 0 2>>"$DIAG"); rc=$?
      if [ $rc -ne 0 ]; then lg prompt "luksui rc=$rc (erro); retry"; sleep 1; continue; fi
      printf '%s' "$PASS" | "$CS" luksOpen --disable-locks --allow-discards "$UDATA" "$MAP" - 2>>"$DIAG"; orc=$?
      if [ $orc -eq 0 ]; then
        # userdata abriu; abre o /cache com a MESMA senha
        printf '%s' "$PASS" | "$CS" luksOpen --disable-locks --allow-discards "$CACHE" "$MAPC" - 2>>"$DIAG"; crc=$?
        PASS=""
        [ $crc -eq 0 ] && { lg prompt "luksOpen data+cache OK"; break; }
        "$CS" luksClose --disable-locks "$MAP" 2>/dev/null   # fail-closed: nao monta so metade
        lg prompt "cache luksOpen rc=$crc (data abriu, cache nao); repete"; bad="--bad"; continue
      fi
      PASS=""
      if [ $orc -eq 2 ]; then bad="--bad"; lg prompt "senha incorreta; repete";
      else lg prompt "cryptsetup rc=$orc (ERRO, nao senha); repete"; bad="--bad"; fi
    done
    i=0; while { [ ! -e /dev/block/mapper/$MAP ] || [ ! -e /dev/block/mapper/$MAPC ]; } && [ $i -lt 100 ]; do sleep 0.05; i=$((i+1)); done
    { [ -e /dev/block/mapper/$MAP ] && [ -e /dev/block/mapper/$MAPC ]; } || lg prompt "AVISO: mapper(s) nao apareceram"
    lg prompt "mappers prontos; late-fs monta /data e /cache"
    ;;

  *) lg "?" "arg invalido: $1" ;;
esac
sync
exit 0
