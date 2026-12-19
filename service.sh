# service.sh
#
# By Jv3xz0
#
# 03-19-2000

PATH=$PATH:/system/bin:/system/xbin:/vendor/bin
export PATH
modDir=${0%/*}
engineDir=$modDir/engine
dataDir=${JX_DATA:-/data/adb/jxtweaks}
describe() {
  sed "s/^description=.*/description=$1 Built to make your device better./" "$modDir/module.prop" > "$modDir/module.prop.tmp" &&
    cat "$modDir/module.prop.tmp" > "$modDir/module.prop"
  rm -f "$modDir/module.prop.tmp"
}
alive() {
  "$engineDir/jxdaemon" --data "$dataDir" ctl ping > /dev/null 2>&1
}
alive || describe "[❌ Tweaks inactive!]"
mkdir -p "$dataDir"
chmod 700 "$dataDir"
until [ "$(getprop sys.boot_completed)" = "1" ]; do
  sleep 5
done
sleep 15
if [ ! -x "$engineDir/jxdaemon" ]; then
  printf '%s\tE\tJXDaemon missing or not executable at %s\n' "$(date +%s)" "$engineDir/jxdaemon" >> "$dataDir/jx.log"
  exit 0
fi
if [ -f "$dataDir/daemon.out" ] && [ "$(wc -c < "$dataDir/daemon.out")" -gt 65536 ]; then
  : > "$dataDir/daemon.out"
fi
sh "$engineDir/jxprofiler/jxprofiler.sh" generate
if grep -q '^tweak\..*=0' "$dataDir/active.conf" 2> /dev/null; then
  (sleep 60; sh "$engineDir/jxprofiler/jxprofiler.sh" generate) > /dev/null 2>&1 &
fi
crashes=0
bootWaits=0
windowStart=$(date +%s)
while true; do
  "$engineDir/jxdaemon" --data "$dataDir" run >> "$dataDir/daemon.out" 2>&1 &
  pid=$!
  while kill -0 "$pid" 2> /dev/null; do
    if alive; then
      describe "[😋 Tweaks applied!]"
      break
    fi
    sleep 1
  done
  wait "$pid"
  code=$?
  [ "$code" -eq 3 ] || describe "[❌ Tweaks inactive!]"
  if [ "$code" -eq 126 ] || [ "$code" -eq 127 ]; then
    printf '%s\tE\tJXDaemon cannot execute (exit %s): cpu abi list %s, kernel %s\n' "$(date +%s)" "$code" "$(getprop ro.product.cpu.abilist)" "$(uname -m)" >> "$dataDir/jx.log"
    break
  fi
  if [ "$code" -eq 4 ] && [ "$bootWaits" -lt 60 ]; then
    [ "$bootWaits" -eq 0 ] && printf '%s\tE\tJXDaemon waiting for boot to finish, retrying\n' "$(date +%s)" >> "$dataDir/jx.log"
    bootWaits=$((bootWaits + 1))
    sleep 5
    continue
  fi
  if [ "$code" -eq 0 ] || [ "$code" -eq 3 ]; then
    break
  fi
  now=$(date +%s)
  if [ $((now - windowStart)) -gt 600 ]; then
    crashes=0
    windowStart=$now
  fi
  crashes=$((crashes + 1))
  printf '%s\tE\tJXDaemon exited with code %s (restart %s of 5)\n' "$now" "$code" "$crashes" >> "$dataDir/jx.log"
  if [ "$crashes" -ge 5 ]; then
    "$engineDir/jxdaemon" --data "$dataDir" recover >> "$dataDir/daemon.out" 2>&1
    break
  fi
  sleep 5
done
