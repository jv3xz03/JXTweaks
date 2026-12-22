#!/bin/sh
# fakedisplay.sh
#
# SIMULATED display and settings services for host tests. Installed as "settings" and "dumpsys".
# Proves daemon logic only, never real device behaviour.
#
# Env: RF_DIR state dir, RF_MODEL multi|single|fail, RF_FMT new|old (fps= or refreshRate=),
#      RF_IGNORE=1 (panel ignores the settings, like OEM controlled rates),
#      RF_NOGET, RF_PUTFAIL (put silently ignored), RF_NOISE (warning line before a value),
#      RF_LAG=N (a written value shows up only after N reads).

name=${0##*/}
mkdir -p "$RF_DIR/s"
printf '%s %s\n' "$name" "$*" >> "$RF_DIR/calls.log"

if [ "$name" = settings ]; then
  op=$1; ns=$2; key=$3
  [ "$ns" = system ] || exit 0
  case $op in
    get)
      [ -n "$RF_NOGET" ] && exit 1
      [ -n "$RF_NOISE" ] && echo "WARNING: settings service attached late"
      if [ -f "$RF_DIR/s/$key.late" ]; then
        left=$(cat "$RF_DIR/s/$key.late")
        if [ "$left" -gt 0 ]; then
          echo $((left - 1)) > "$RF_DIR/s/$key.late"
        else
          mv "$RF_DIR/s/$key.new" "$RF_DIR/s/$key"
          rm -f "$RF_DIR/s/$key.late"
        fi
      fi
      if [ -f "$RF_DIR/s/$key" ]; then cat "$RF_DIR/s/$key"; echo; else echo null; fi ;;
    put)
      [ -n "$RF_PUTFAIL" ] && exit 0
      if [ -n "$RF_LAG" ]; then
        printf '%s' "$4" > "$RF_DIR/s/$key.new"
        echo "$RF_LAG" > "$RF_DIR/s/$key.late"
        exit 0
      fi
      printf '%s' "$4" > "$RF_DIR/s/$key" ;;
    delete)
      [ -n "$RF_PUTFAIL" ] && exit 0
      rm -f "$RF_DIR/s/$key" ;;
  esac
  exit 0
fi

[ "$RF_MODEL" = fail ] && { echo "Can't find service: display"; exit 20; }
[ "$1" = display ] || exit 0
key=fps; [ "$RF_FMT" = old ] && key=refreshRate

mode() { echo "    DisplayMode{id=$1, width=$2, height=$3, $key=$4.000004, vsync=$4.000004, alternativeRefreshRates=[]}"; }

active=1
activeHz=60
if [ -z "$RF_IGNORE" ] && [ -f "$RF_DIR/s/peak_refresh_rate" ]; then
  case $(cat "$RF_DIR/s/peak_refresh_rate") in
    120*) active=3; activeHz=120 ;;
    90*) active=2; activeHz=90 ;;
    60*) activeHz=60 ;;
  esac
fi

if [ "$RF_MODEL" = modern ]; then
  active=2
  [ "$activeHz" = 90 ] && active=1
  echo "Display Devices: size=1"
  echo "  DisplayDeviceInfo{\"Built-in Screen\": uniqueId=\"local:0\", 1080 x 2400, modeId $active, renderFrameRate $activeHz.0, defaultModeId 1, userPreferredModeId -1, supportedModes [{id=1, width=1080, height=2400, fps=90.0, vsync=90.0, synthetic=false, alternativeRefreshRates=[60.0], supportedHdrTypes=[]}, {id=2, width=1080, height=2400, fps=60.0, vsync=60.0, synthetic=false, alternativeRefreshRates=[90.0], supportedHdrTypes=[]}], colorMode 0, supportedColorModes [0], type INTERNAL, state ON}"
  echo "    mActiveModeId=$active"
  echo "    mDefaultModeId=1"
  echo "    mSfDisplayModes="
  echo "      DisplayMode{id=0, width=1080, height=2400, peakRefreshRate=90.0, vsyncRate=90.0, group=0}"
  echo "      DisplayMode{id=1, width=1080, height=2400, peakRefreshRate=60.0, vsyncRate=60.0, group=0}"
  sfId=1
  [ "$activeHz" = 90 ] && sfId=0
  echo "    mActiveSfDisplayMode=DisplayMode{id=$sfId, width=1080, height=2400, peakRefreshRate=$activeHz.0, vsyncRate=$activeHz.0, group=0}"
  echo "    mSupportedModes="
  echo "      DisplayModeRecord{mMode={id=1, width=1080, height=2400, fps=90.0, vsync=90.0, synthetic=false}}"
  echo "      DisplayModeRecord{mMode={id=2, width=1080, height=2400, fps=60.0, vsync=60.0, synthetic=false}}"
  echo "  mBaseDisplayInfo=DisplayInfo{\"Built-in Screen\", displayId 0, mode $active, renderFrameRate $activeHz.0, defaultMode 1, supportedModes [{id=1, width=1080, height=2400, fps=90.0, vsync=90.0, synthetic=false}, {id=2, width=1080, height=2400, fps=60.0, vsync=60.0, synthetic=false}]}"
  exit 0
fi

echo "Display Manager State (dumpsys display):"
echo "  mSyncRoot:"
if [ "$RF_MODEL" = single ]; then
  echo "    mDefaultModeId=1"
  mode 1 1080 2400 60
else
  echo "    mDefaultModeId=2"
  mode 1 1080 2400 60
  mode 2 1080 2400 90
  mode 3 1080 2400 120
  mode 4 720 1600 60
  mode 5 720 1600 90
  mode 6 1080 2400 60
fi
echo "    mActiveModeId=$active"
exit 0
