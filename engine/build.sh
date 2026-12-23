# build.sh
#
# By Jv3xz0
#
# 03-19-2000

case $0 in
  */*) engineDir=$(cd "${0%/*}" && pwd) ;;
  *) engineDir=$(pwd) ;;
esac
projectDir=$(dirname "$engineDir")
daemonDir=$engineDir/daemon
version=$(sed -n 's/^version=//p' "$projectDir/module.prop")
apiLevel=${JX_API:-24}
ndkAbis="arm64-v8a:aarch64-linux-android armeabi-v7a:armv7-linux-androideabi"
abis="$ndkAbis riscv64:riscv64-linux-android x86:i686-linux-android x86_64:x86_64-linux-android"
targetDir=${CARGO_TARGET_DIR:-$daemonDir/target}
export CARGO_TARGET_DIR="$targetDir"
export JX_VERSION="$version"
toolchain=
zygiskHeader=https://raw.githubusercontent.com/topjohnwu/zygisk-module-sample/master/module/jni/zygisk.hpp

fail() {
  echo "build.sh: $1" >&2
  exit 1
}

usage() {
  echo "usage: sh engine/build.sh test|daemon|native|package" >&2
  echo "  test     run daemon unit tests on this machine" >&2
  echo "  daemon   cross-compile JXDaemon for arm64-v8a and armeabi-v7a (needs rustup targets and ANDROID_NDK_HOME)" >&2
  echo "  native   compile JXDaemon for every ABI this device can build (Termux: pkg install rust)" >&2
  echo "  package  create the flashable JXTweaks-$version.zip from the built daemon binaries" >&2
  exit 2
}

cleanBin() {
  if [ -d "$engineDir/bin" ]; then
    rm -rf "$engineDir/bin"
  fi
}

needCargo() {
  command -v cargo > /dev/null 2>&1 || fail "cargo not found (PC: https://rustup.rs, Termux: pkg install rust)"
}

elfAbi() {
  case $(od -An -tx1 -N20 "$1" 2> /dev/null | tr -d ' \n') in
    7f454c4602*b700) echo arm64-v8a ;;
    7f454c4601*2800) echo armeabi-v7a ;;
    7f454c4602*f300) echo riscv64 ;;
    7f454c4601*0300) echo x86 ;;
    7f454c4602*3e00) echo x86_64 ;;
  esac
}

installBin() {
  abi=$1
  dest=$engineDir/bin/$abi/jxdaemon
  mkdir -p "$engineDir/bin/$abi"
  cp "$2" "$dest" || fail "no binary produced for $abi"
  if [ "$(elfAbi "$dest")" != "$abi" ]; then
    echo "build.sh: $2 is not a $abi ELF" >&2
    rm -rf "$engineDir/bin/$abi"
    return 1
  fi
  echo "built $abi: $(wc -c < "$dest") bytes"
}

buildAbi() {
  abi=$1
  triple=$2
  if [ "$triple" = "$host" ]; then
    cargo build --release --manifest-path "$daemonDir/Cargo.toml" || return 1
    installBin "$abi" "$targetDir/release/jxdaemon"
    return
  fi
  libDir=$(rustc --print target-libdir --target "$triple" 2> /dev/null)
  if ! ls "$libDir"/libstd-* > /dev/null 2>&1; then
    echo "skipped $abi: no Rust std for $triple"
    return 2
  fi
  case $triple in
    armv7-*) clangTarget=armv7a-linux-androideabi$apiLevel ;;
    riscv64-*) clangTarget=${triple}35 ;;
    *) clangTarget=$triple$apiLevel ;;
  esac
  mkdir -p "$targetDir"
  linker=$targetDir/$triple-linker
  ndkLib=$PREFIX/$(echo "$triple" | sed 's/^armv7/arm/')/lib
  libFlags=
  [ ! -d "$ndkLib" ] || libFlags="-B$ndkLib -L$ndkLib"
  printf '#!%s\nexec clang --target=%s %s "$@"\n' "$(command -v sh)" "$clangTarget" "$libFlags" > "$linker"
  chmod 755 "$linker"
  if ! echo 'fn main() {}' | rustc --target "$triple" -C linker="$linker" -o "$targetDir/jxProbe" - > /dev/null; then
    echo "skipped $abi: clang cannot link $clangTarget"
    return 2
  fi
  linkerVar=CARGO_TARGET_$(echo "$triple" | tr 'a-z-' 'A-Z_')_LINKER
  env "$linkerVar=$linker" cargo build --release --manifest-path "$daemonDir/Cargo.toml" --target "$triple" || return 1
  installBin "$abi" "$targetDir/$triple/release/jxdaemon"
}

buildZygisk() {
  src=$engineDir/zygisk
  if [ ! -f "$src/zygisk.hpp" ]; then
    curl -fsSL "$zygiskHeader" -o "$src/zygisk.hpp" || fail "could not download zygisk.hpp, put it in engine/zygisk/"
  fi
  rm -rf "$projectDir/zygisk"
  mkdir -p "$projectDir/zygisk"
  cxx=clang++
  [ -z "$toolchain" ] || cxx=$toolchain/clang++
  for entry in $abis; do
    abi=${entry%%:*}
    triple=${entry##*:}
    case $abi in
      armeabi-v7a) target=armv7a-linux-androideabi$apiLevel ;;
      riscv64) target=${triple}35 ;;
      *) target=$triple$apiLevel ;;
    esac
    libFlags=
    ndkLib=$PREFIX/$(echo "$triple" | sed 's/^armv7/arm/')/lib
    [ -n "$toolchain" ] || [ ! -d "$ndkLib" ] || libFlags="-B$ndkLib -L$ndkLib"
    if "$cxx" --target=$target $libFlags -shared -fPIC -std=c++17 -O2 -s -fvisibility=hidden -fno-exceptions -fno-rtti -fno-threadsafe-statics -nostdlib++ -o "$projectDir/zygisk/$abi.so" "$src/spoof.cpp"; then
      echo "built zygisk $abi"
    else
      rm -f "$projectDir/zygisk/$abi.so"
      echo "skipped zygisk $abi"
    fi
  done
  [ -f "$projectDir/zygisk/arm64-v8a.so" ] || [ -f "$projectDir/zygisk/armeabi-v7a.so" ] || fail "zygisk compile failed for both ARM ABIs"
}

buildNdk() {
  ndk=${ANDROID_NDK_HOME:-$ANDROID_NDK_ROOT}
  [ -n "$ndk" ] && [ -d "$ndk" ] || fail "set ANDROID_NDK_HOME to an Android NDK (r23 or newer)"
  needCargo
  case $(uname -s) in
    Linux) hostTag=linux-x86_64 ;;
    Darwin) hostTag=darwin-x86_64 ;;
    *) fail "unsupported build host $(uname -s)" ;;
  esac
  toolchain=$ndk/toolchains/llvm/prebuilt/$hostTag/bin
  [ -d "$toolchain" ] || fail "NDK toolchain not found at $toolchain"
  export CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="$toolchain/aarch64-linux-android$apiLevel-clang"
  export CARGO_TARGET_ARMV7_LINUX_ANDROIDEABI_LINKER="$toolchain/armv7a-linux-androideabi$apiLevel-clang"
  for linker in "$CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER" "$CARGO_TARGET_ARMV7_LINUX_ANDROIDEABI_LINKER"; do
    [ -x "$linker" ] || fail "compiler not found: $linker"
  done
  cleanBin
  for entry in $ndkAbis; do
    triple=${entry##*:}
    cargo build --release --manifest-path "$daemonDir/Cargo.toml" --target "$triple" || fail "compile failed for ${entry%%:*} (missing target? rustup target add $triple)"
    installBin "${entry%%:*}" "$targetDir/$triple/release/jxdaemon" || fail "wrong architecture for ${entry%%:*}"
  done
  buildZygisk
}

buildNative() {
  needCargo
  host=$(rustc -vV | sed -n 's/^host: //p')
  [ -n "$host" ] || fail "rustc not found (Termux: pkg install rust)"
  cleanBin
  built=
  skipped=
  failed=
  hostFailed=
  for entry in $abis; do
    buildAbi "${entry%%:*}" "${entry##*:}"
    case $? in
      0) built="$built $abi" ;;
      2) skipped="$skipped $abi" ;;
      *)
        failed="$failed $abi"
        [ "$triple" != "$host" ] || hostFailed=$abi
        ;;
    esac
  done
  echo "built:${built:- none}"
  echo "skipped:${skipped:- none}"
  echo "failed:${failed:- none}"
  [ -z "$hostFailed" ] || fail "compile failed for $hostFailed"
  [ -n "$built" ] || fail "no ABI could be built"
  buildZygisk
}

packageModule() {
  command -v zip > /dev/null 2>&1 || fail "zip is required (Termux: pkg install zip)"
  set --
  for entry in $abis; do
    abi=${entry%%:*}
    binary=engine/bin/$abi/jxdaemon
    [ -f "$projectDir/$binary" ] || continue
    [ "$(elfAbi "$projectDir/$binary")" = "$abi" ] || fail "$binary is not a $abi ELF, rebuild"
    set -- "$@" "$binary"
  done
  [ $# -gt 0 ] || fail "no daemon binary in engine/bin, run: sh engine/build.sh daemon (NDK) or native (this device)"
  ls "$projectDir"/zygisk/*.so > /dev/null 2>&1 || fail "no zygisk library, run daemon or native first"
  out=$projectDir/JXTweaks-$version.zip
  rm -f "$out"
  [ -f "$projectDir/webroot/banner.png" ] || fail "banner not found at webroot/banner.png"
  (cd "$projectDir" && zip -r -X -q "$out" module.prop customize.sh service.sh uninstall.sh games.txt LICENSE META-INF webroot \
    engine/jxprofiler engine/profiles zygisk "$@") || fail "zip failed"
  (cd "$projectDir" && zip -j -X -q "$out" webroot/banner.png) || fail "banner packaging failed"
  echo "created $out with: $*"
}

case $1 in
  test) needCargo; cargo test --manifest-path "$daemonDir/Cargo.toml" ;;
  daemon) buildNdk ;;
  native) buildNative ;;
  package)
    if ! ls "$engineDir"/bin/*/jxdaemon > /dev/null 2>&1 && [ -n "${ANDROID_NDK_HOME:-$ANDROID_NDK_ROOT}" ]; then
      buildNdk
    fi
    packageModule
    ;;
  *) usage ;;
esac
