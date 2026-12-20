minApi=26
if [ "$KSU" = "true" ]; then
  rootSolution=KernelSU
elif [ "$APATCH" = "true" ]; then
  rootSolution=APatch
else
  rootSolution=Magisk
fi
version=$(sed -n 's/^version=//p' "$MODPATH/module.prop")
dataDir=${JX_DATA:-/data/adb/jxtweaks}
installed=${JX_INSTALLED:-/data/adb/modules/jxtweaks}
if [ -f "$installed/module.prop" ]; then
  installKind=update
else
  installKind="fresh install"
fi
mkdir -p "$dataDir"
chmod 700 "$dataDir"
: > "$dataDir/jx.log"
logLine() {
  printf '%s\t%s\t%s\n' "$(date +%s)" "$1" "$2" >> "$dataDir/jx.log"
}
fail() {
  logLine E "$installKind failed: $1"
  abort "! $1"
}
logLine S "$installKind $version started"
ui_print "- JX Tweaks $version by Jv3xz0 ($installKind)"
ui_print "- Root solution: $rootSolution"
[ "$API" -ge "$minApi" ] || fail "Android 8.0 or newer is required, this device has API $API"
abiList=$(getprop ro.product.cpu.abilist 2> /dev/null)
case "$ARCH" in
  arm64) abis="arm64-v8a armeabi-v7a" ;;
  arm) abis="armeabi-v7a arm64-v8a" ;;
  *) fail "Unsupported architecture: $ARCH (arm64 or arm required)" ;;
esac
case "$abiList" in
  arm64*) abis="arm64-v8a armeabi-v7a" ;;
  armeabi*) abis="armeabi-v7a arm64-v8a" ;;
esac
daemonBinary=
found=0
for abi in $abis; do
  candidate=$MODPATH/engine/bin/$abi/jxdaemon
  [ -f "$candidate" ] || continue
  found=1
  if [ "$BOOTMODE" = "true" ]; then
    chmod 0755 "$candidate"
    if ! "$candidate" --data "$dataDir" version > /dev/null 2>&1; then
      logLine E "JXDaemon $abi cannot run on this device"
      continue
    fi
  fi
  daemonBinary=$candidate
  break
done
[ "$found" = 1 ] || fail "JXDaemon is missing for ${abis%% *}. Build the module with engine/build.sh"
[ -n "$daemonBinary" ] || fail "No JXDaemon binary runs on this device (cpu abi list: ${abiList:-unknown}, kernel $(uname -m)). Build one on the device with engine/build.sh native"
logLine S "JXDaemon $abi selected (cpu abi list: ${abiList:-unknown}, kernel $(uname -m))"
if [ "$BOOTMODE" = "true" ]; then
  for tool in getprop pm cmd dumpsys settings; do
    command -v "$tool" > /dev/null 2>&1 || fail "Required Android tool is missing: $tool"
  done
  [ -r /proc/stat ] && [ -r /proc/meminfo ] || fail "Kernel does not expose /proc/stat and /proc/meminfo"
  ls -d /sys/devices/system/cpu/cpufreq/policy* /sys/devices/system/cpu/cpu0/cpufreq > /dev/null 2>&1 || fail "Kernel does not expose cpufreq controls"
  chmod 0755 "$daemonBinary"
  detected=$("$daemonBinary" --data "$dataDir" detect 2> /dev/null) || fail "JXDaemon cannot run on this device"
  ui_print "- Chipset: $(printf '%s\n' "$detected" | sed -n 's/^socVendor=//p') $(printf '%s\n' "$detected" | sed -n 's/^socName=//p')"
  ui_print "- Android API $API, kernel $(uname -r)"
  ui_print "- Compatibility check passed. Unsupported optional tweaks are skipped"
  checkResult="compatibility check passed"
else
  ui_print "- Not booted: hardware checks skipped"
  checkResult="hardware checks skipped (recovery install)"
fi
conflictLog=
modulesDir=${JX_MODULES:-/data/adb/modules}
if [ "$BOOTMODE" = "true" ] || [ -n "$JX_MODULES" ]; then
  . "$MODPATH/engine/jxconflicts.sh"
  conflictFile="$dataDir/conflicts.tmp"
  ui_print "- Conflict check: detecting conflicting modules..."
  conflictStart=$(date +%s)
  jxFindConflicts "$modulesDir" "$conflictFile"
  ui_print "- Conflict check: checked $jxScanned installed module(s) in $(($(date +%s) - conflictStart))s"
  if [ -s "$conflictFile" ]; then
    conflictIds=$(cut -d'|' -f1 "$conflictFile" | tr '\n' ' ')
    ui_print "- Conflict check: found modules that may fight with JX Tweaks"
    while IFS='|' read -r cId cName cCats; do
      ui_print "  * $cName ($cId)"
      ui_print "    Why: it keeps running in the background and rewrites $(jxCatText "$cCats")."
    done < "$conflictFile"
    ui_print "- JX Tweaks sets the same values while a game runs, then restores the originals."
    ui_print "  Two tuners overwriting each other cause unstable clocks, failed tweak tests and wrong restores."
    ui_print "- Vol Up   = continue and uninstall the module(s) above (removed at reboot)"
    ui_print "- Vol Down = continue and keep them"
    ui_print "- No key in ${JX_KEY_TIMEOUT:-20}s continues and uninstalls them"
    key=$(jxWaitKey "${JX_KEY_TIMEOUT:-20}")
    case $key in
      down)
        ui_print "- Keeping the conflicting module(s)"
        conflictLog="conflict check: kept$(printf ' %s' $conflictIds) by choice"
        ;;
      up)
        while IFS='|' read -r cId cName cCats; do
          : > "$modulesDir/$cId/remove"
          ui_print "- $cName will be removed at the next reboot"
        done < "$conflictFile"
        conflictLog="conflict check: removing$(printf ' %s' $conflictIds) at reboot by choice"
        ;;
      *)
        while IFS='|' read -r cId cName cCats; do
          : > "$modulesDir/$cId/remove"
          ui_print "- $cName will be removed at the next reboot"
        done < "$conflictFile"
        ui_print "- No key pressed: uninstalling the conflicting module(s)"
        conflictLog="conflict check: removing$(printf ' %s' $conflictIds) at reboot, no key pressed"
        ;;
    esac
  else
    ui_print "- Conflict check: no conflicting modules found"
    conflictLog="conflict check: no conflicting modules"
  fi
  rm -f "$conflictFile" "$conflictFile.work"
else
  conflictLog="conflict check skipped (recovery install)"
fi
mv "$daemonBinary" "$MODPATH/engine/jxdaemon"
rm -rf "$MODPATH/engine/bin"
set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm "$MODPATH/engine/jxdaemon" 0 0 0755
set_perm "$MODPATH/engine/jxprofiler/jxprofiler.sh" 0 0 0755
set_perm "$MODPATH/service.sh" 0 0 0755
set_perm "$MODPATH/uninstall.sh" 0 0 0755
ui_print "- Nothing is applied during boot. JXDaemon starts after boot completes"
ui_print "- Open the module WebUI to choose games"
if [ -x "$installed/engine/jxdaemon" ]; then
  "$installed/engine/jxdaemon" --data "$dataDir" ctl stop > /dev/null 2>&1
  sleep 2
fi
if [ -f "$installed/module.prop" ]; then
  sed -i "s/^description=.*/description=Not the best but works best/" "$installed/module.prop"
fi
[ -f "$dataDir/notifList.txt" ] || cp "$MODPATH/notifList.txt" "$dataDir/notifList.txt" 2> /dev/null
rm -f "$dataDir/daemon.out"
: > "$dataDir/jx.log"
logLine S "$checkResult"
[ -z "$conflictLog" ] || logLine S "$conflictLog"
logLine S "$installKind $version complete, reboot to activate"
