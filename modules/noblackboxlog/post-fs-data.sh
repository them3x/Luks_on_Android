#!/system/bin/sh
MP=/data/adb/magisk/magiskpolicy
$MP --live "allow blackbox_file blackbox_file filesystem associate" 2>/dev/null
$MP --live "allow magisk blackbox_file dir mounton" 2>/dev/null
$MP --live "allow magisk blackbox_file dir { relabelto relabelfrom }" 2>/dev/null
$MP --live "allow magisk system_data_file dir relabelfrom" 2>/dev/null

# mantem o sysdump do kernel DESLIGADO (panic com o aparelho ligado nao captura
# nada; o uboot nao tem dump pra gravar em claro no sysdumpdb)
setprop vendor.debug.sysdump.enabled false
setprop persist.vendor.sysdump off
[ -w /proc/sprd_sysdump ] && echo off > /proc/sprd_sysdump 2>/dev/null

# desliga os loggers que gravam em /blackbox
setprop persist.sys.unievent.enabled 0
setprop debug.unisocstab.enable off
stop ylog 2>/dev/null
stop uniStabService 2>/dev/null
stop uniview 2>/dev/null

# desfaz qualquer bind antigo por-subpasta (migracao)
for d in ylog unisoc-stability uniview; do umount /blackbox/$d 2>/dev/null; done
rm -rf /data/blackbox_redir 2>/dev/null

# destino unico no LUKS para o /blackbox INTEIRO
mkdir -p /data/blackbox_all/ylog /data/blackbox_all/unisoc-stability /data/blackbox_all/uniview
chcon u:object_r:blackbox_file:s0 /data/blackbox_all /data/blackbox_all/ylog /data/blackbox_all/unisoc-stability /data/blackbox_all/uniview 2>/dev/null

# se /blackbox ainda nao esta no LUKS, limpa o residuo fisico em claro e bind do mount inteiro
if [ "$(stat -c %d /blackbox 2>/dev/null)" != "$(stat -c %d /data/blackbox_all 2>/dev/null)" ]; then
  rm -rf /blackbox/* 2>/dev/null
  mount -o bind /data/blackbox_all /blackbox
fi
sync
