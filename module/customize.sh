# Settings app and hooks: install the APK this module ships while the module is flashed, so LSPosed
# points at it before the reboot that activates the module. A failed install (e.g. a different
# signing key) is left as it is and logged to install.log; the installed app is never uninstalled.
PACKAGE=local.jiege.camera
APK=$(ls "$MODPATH"/omnicam-muse-*.apk 2>/dev/null | head -n 1)
STAGED=/data/local/tmp/omnicam-muse-module.apk
HAVE=$(dumpsys package "$PACKAGE" 2>/dev/null | sed -n 's/.*versionCode=\([0-9]*\).*/\1/p' | head -n 1)
WANT=$(sed -n 's/^versionCode=//p' "$MODPATH/module.prop")
if [ -n "$APK" ] && cp "$APK" "$STAGED" && chmod 0644 "$STAGED"; then
    RESULT=$(pm install -r -d "$STAGED" 2>&1)
    rm -f "$STAGED"
else
    RESULT="APK missing or not staged"
fi
printf 'installed %s -> %s: %s\n' "${HAVE:-none}" "$WANT" "$RESULT" > "$MODPATH/install.log"
ui_print "- Settings app: $RESULT"

# POP, GR and tilt-shift streams (patches/camera_unit_config.json): added to the phone's own factory file, so
# the result fits its firmware. A plain bind of /odm shows the factory files under this module's own mounts.
CONFIG=etc/camera/config/camera_unit_config
FACTORY=$MODPATH/factory_odm
OUT=$MODPATH/payload/camera_unit_config
RESULT="factory file not readable"
mkdir -p "$FACTORY"
if mount --bind /odm "$FACTORY"; then
    cp "$FACTORY/$CONFIG" "$MODPATH/factory.json"
    umount "$FACTORY"
    RESULT=$(CLASSPATH="$APK" app_process /system/bin local.jiege.install.ConfigPatch \
        "$MODPATH/factory.json" "$MODPATH/patches/camera_unit_config.json" "$MODPATH/patched.json" 2>&1 | tail -n 1)
    [ -s "$MODPATH/patched.json" ] && mv "$MODPATH/patched.json" "$OUT"
fi
rm -f "$MODPATH/factory.json" "$MODPATH/patched.json"
rmdir "$FACTORY"
echo "camera_unit_config: $RESULT" >> "$MODPATH/install.log"
ui_print "- POP camera streams: $RESULT"
