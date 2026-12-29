#!/system/bin/sh

ui_print "Installing LinYi..."
ABI="$(getprop ro.product.cpu.abi)"
case "$ABI" in
  arm64-v8a|arm64*)
    ARCH="arm64-v8a"
    ;;
  armeabi-v7a|armeabi*)
    ARCH="armeabi-v7a"
    ;;
  *)
    abort "Unsupported CPU ABI: $ABI (ARM64/ARM32 only)"
    ;;
esac

[ -f "$MODPATH/bin/$ARCH/volume_music_daemon" ] || \
  abort "Missing binary for $ARCH"
cp -f "$MODPATH/bin/$ARCH/volume_music_daemon" \
  "$MODPATH/volume_music_daemon" || abort "Cannot install daemon"
chmod 0755 "$MODPATH/volume_music_daemon"

# Only the selected architecture is kept in the installed module.
rm -rf "$MODPATH/bin"
set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm "$MODPATH/volume_music_daemon" 0 0 0755
set_perm "$MODPATH/service.sh" 0 0 0755
set_perm "$MODPATH/uninstall.sh" 0 0 0755
set_perm "$MODPATH/config.conf" 0 0 0644
ui_print "Selected $ARCH. Reboot before use."
