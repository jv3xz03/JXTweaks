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
mkdir -p "$dataDir/spoof"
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
elfAbi() {
  case $(od -An -tx1 -N20 "$1" 2> /dev/null | tr -d ' \n') in
    7f454c4602*b700) echo arm64-v8a ;;
    7f454c4601*2800) echo armeabi-v7a ;;
    7f454c4602*f300) echo riscv64 ;;
    7f454c4601*0300) echo x86 ;;
    7f454c4602*3e00) echo x86_64 ;;
  esac
}
abiList=$(getprop ro.product.cpu.abilist 2> /dev/null)
[ -n "$abiList" ] || abiList=$(getprop ro.product.cpu.abi 2> /dev/null)
if [ -z "$abiList" ]; then
  case "$ARCH" in
    arm64) abiList=arm64-v8a,armeabi-v7a ;;
    arm) abiList=armeabi-v7a ;;
    x64) abiList=x86_64,x86 ;;
    x86 | riscv64) abiList=$ARCH ;;
    *) fail "Unsupported architecture: $ARCH" ;;
  esac
fi
daemonBinary=
found=0
for abi in $(echo "$abiList" | tr ',' ' '); do
  candidate=$MODPATH/engine/bin/$abi/jxdaemon
  [ -f "$candidate" ] || continue
  found=1
  if [ "$(elfAbi "$candidate")" != "$abi" ]; then
    logLine E "JXDaemon $abi has the wrong ELF architecture"
    continue
  fi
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
[ "$found" = 1 ] || fail "JXDaemon is missing for $abiList. Build the module with engine/build.sh"
[ -n "$daemonBinary" ] || fail "No JXDaemon binary runs on this device (cpu abi list: $abiList, kernel $(uname -m)). Build one on the device with engine/build.sh native"
logLine S "JXDaemon $abi selected (cpu abi list: $abiList, kernel $(uname -m))"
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
ui_print "- Anti Conflict: built in"
ui_print "  Every value JX Tweaks sets during a game is locked and rewritten instantly if another module changes it."
ui_print "  Modules that tune the same CPU, GPU, memory or I/O values may not work while a game runs."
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
rm -f "$dataDir/daemon.out"
: > "$dataDir/jx.log"
logLine S "$checkResult"
logLine S "anti conflict built in"
logLine S "$installKind $version complete, reboot to activate"