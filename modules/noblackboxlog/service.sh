#!/system/bin/sh
# tardio: pega o ylog que o trigger do logd tenta subir no boot
sleep 20
setprop persist.sys.unievent.enabled 0
setprop debug.unisocstab.enable off
stop ylog 2>/dev/null
stop uniStabService 2>/dev/null
stop uniview 2>/dev/null
