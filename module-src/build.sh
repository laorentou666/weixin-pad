#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SRC_DIR="$ROOT_DIR/module-src"
WORK_DIR="$ROOT_DIR/work"
TMP_DIR="$WORK_DIR/tmp"
BUILD_DIR="$WORK_DIR/build"
DIST_DIR="$ROOT_DIR/dist"
VERSION_TAG="${VERSION_TAG:-v1.0.0}"

# Auto-detect ONDK / Android NDK LLVM prebuilt bin directory
detect_ndk_bin() {
  if [ -n "${ONDK_BIN:-}" ] && [ -d "$ONDK_BIN" ]; then
    echo "$ONDK_BIN"
    return 0
  fi
  local candidates=(
    "$ROOT_DIR/tools/ondk"
    "${ANDROID_NDK_LATEST_HOME:-}"
    "${ANDROID_NDK_HOME:-}"
    "${ANDROID_NDK_ROOT:-}"
  )
  if [ -d "/usr/local/lib/android/sdk/ndk" ]; then
    for ndk_ver in /usr/local/lib/android/sdk/ndk/*; do
      [ -d "$ndk_ver" ] && candidates+=("$ndk_ver")
    done
  fi
  for base in "${candidates[@]}"; do
    [ -n "$base" ] && [ -d "$base/toolchains/llvm/prebuilt" ] || continue
    for host_dir in "$base"/toolchains/llvm/prebuilt/*; do
      if [ -x "$host_dir/bin/aarch64-linux-android24-clang++" ]; then
        echo "$host_dir/bin"
        return 0
      fi
    done
  done
  echo "ERROR: Could not locate Android NDK / ONDK toolchain. Set ANDROID_NDK_HOME or ONDK_BIN." >&2
  return 1
}

detect_python() {
  for py in python3 python3.15 /config/.local/bin/python3.15 python; do
    if command -v "$py" >/dev/null 2>&1; then
      command -v "$py"
      return 0
    fi
  done
  return 1
}

NDK_BIN="$(detect_ndk_bin)"

export TMPDIR="$TMP_DIR"
mkdir -p "$TMP_DIR" "$BUILD_DIR/stage" "$DIST_DIR"

echo "=== [1/4] Building & running Bionic C++20 unit & COW integration tests ==="
HOST_ARCH="$(uname -m)"
if [ "$HOST_ARCH" = "x86_64" ] && [ -x "$NDK_BIN/x86_64-linux-android26-clang++" ]; then
  "$NDK_BIN/x86_64-linux-android26-clang++" \
    -std=c++20 -O2 -Wall -Wextra -Werror -static \
    "$SRC_DIR/tests/test_wxpad.cpp" \
    -o "$BUILD_DIR/test_wxpad"
  "$BUILD_DIR/test_wxpad" "$TMP_DIR"
else
  "$NDK_BIN/aarch64-linux-android26-clang++" \
    -std=c++20 -O2 -Wall -Wextra -Werror -static \
    "$SRC_DIR/tests/test_wxpad.cpp" \
    -o "$BUILD_DIR/test_wxpad"
  if [ "$HOST_ARCH" = "aarch64" ] || [ "$HOST_ARCH" = "arm64" ]; then
    "$BUILD_DIR/test_wxpad" "$TMP_DIR"
  fi
fi

COMMON_CXXFLAGS=(
  -std=c++20
  -Os
  -flto
  -fPIC
  -shared
  -fvisibility=hidden
  -fno-exceptions
  -fno-rtti
  -fno-threadsafe-statics
  -Wall
  -Wextra
  -Werror
)

COMMON_LDFLAGS=(
  -nostdlib++
  -Wl,-z,max-page-size=16384
  -Wl,-z,relro
  -Wl,-z,now
  -Wl,--gc-sections
  -Wl,--exclude-libs,ALL
  -Wl,--no-undefined
  -llog
  -lc
)

echo "=== [2/4] Compiling Zygisk native libraries (arm64-v8a & armeabi-v7a) ==="
mkdir -p "$BUILD_DIR/zygisk"

"$NDK_BIN/aarch64-linux-android24-clang++" \
  "${COMMON_CXXFLAGS[@]}" \
  "$SRC_DIR/cpp/main.cpp" \
  "${COMMON_LDFLAGS[@]}" \
  -o "$BUILD_DIR/zygisk/arm64-v8a.so"

"$NDK_BIN/armv7a-linux-androideabi24-clang++" \
  "${COMMON_CXXFLAGS[@]}" \
  "$SRC_DIR/cpp/main.cpp" \
  "${COMMON_LDFLAGS[@]}" \
  -o "$BUILD_DIR/zygisk/armeabi-v7a.so"

"$NDK_BIN/llvm-strip" --strip-unneeded \
  "$BUILD_DIR/zygisk/arm64-v8a.so" \
  "$BUILD_DIR/zygisk/armeabi-v7a.so"

echo "=== [3/4] Auditing ELF exports, dependencies, and 16 KiB page alignment ==="
for abi in arm64-v8a armeabi-v7a; do
  SO_FILE="$BUILD_DIR/zygisk/$abi.so"
  echo "--- Auditing $abi.so ($(wc -c < "$SO_FILE") bytes) ---"
  DYN_OUT="$("$NDK_BIN/llvm-readelf" -d "$SO_FILE")"
  SYM_OUT="$("$NDK_BIN/llvm-readelf" --dyn-syms "$SO_FILE")"
  SEG_OUT="$("$NDK_BIN/llvm-readelf" -l "$SO_FILE")"
  printf '%s\n' "$DYN_OUT" | grep "NEEDED"
  if printf '%s\n' "$DYN_OUT" | grep -q "libc++"; then
    echo "ERROR: Unexpected libc++ dependency in $abi.so" >&2
    exit 1
  fi
  if ! printf '%s\n' "$SYM_OUT" | grep -q "zygisk_module_entry"; then
    echo "ERROR: Missing exported zygisk_module_entry in $abi.so" >&2
    exit 1
  fi
  printf '%s\n' "$SEG_OUT" | grep "LOAD"
done

echo "=== [4/4] Packaging Magisk / KernelSU flashable ZIP ==="
rm -rf "$BUILD_DIR/stage"
mkdir -p "$BUILD_DIR/stage/zygisk"
cp -a "$SRC_DIR/template/." "$BUILD_DIR/stage/"
mkdir -p "$BUILD_DIR/stage/zygisk"
cp -a "$BUILD_DIR/zygisk/arm64-v8a.so" "$BUILD_DIR/stage/zygisk/arm64-v8a.so"
cp -a "$BUILD_DIR/zygisk/armeabi-v7a.so" "$BUILD_DIR/stage/zygisk/armeabi-v7a.so"

# Sync version tag into module.prop
sed -i "s/^version=.*/version=${VERSION_TAG}/" "$BUILD_DIR/stage/module.prop"

OUT_ZIP="$DIST_DIR/wxpad-zygisk-${VERSION_TAG}.zip"
rm -f "$OUT_ZIP" "$OUT_ZIP.sha256"

if PY_BIN="$(detect_python)"; then
  "$PY_BIN" - "$BUILD_DIR/stage" "$OUT_ZIP" << 'PYEOF'
import os, sys, zipfile

stage_dir, out_zip = sys.argv[1], sys.argv[2]
text_files = {
    "META-INF/com/google/android/update-binary",
    "META-INF/com/google/android/updater-script",
    "module.prop",
    "config.prop",
    "customize.sh",
    "service.sh",
    "action.sh",
}
exec_files = {
    "META-INF/com/google/android/update-binary",
    "service.sh",
    "action.sh",
}

entries = []
for root, _, files in os.walk(stage_dir):
    for f in files:
        full = os.path.join(root, f)
        rel = os.path.relpath(full, stage_dir).replace("\\", "/")
        entries.append((rel, full))
entries.sort()

with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
    for rel, full in entries:
        with open(full, "rb") as fp:
            data = fp.read()
        if rel in text_files:
            data = data.replace(b"\r\n", b"\n")
        info = zipfile.ZipInfo(rel, date_time=(2026, 1, 1, 0, 0, 0))
        info.compress_type = zipfile.ZIP_DEFLATED
        mode = 0o100755 if rel in exec_files else 0o100644
        info.external_attr = (mode & 0xFFFF) << 16
        info.create_system = 3  # Unix
        zf.writestr(info, data)
        print(f"  added: {rel:<46} ({len(data)} bytes)")
PYEOF
elif command -v zip >/dev/null 2>&1; then
  (cd "$BUILD_DIR/stage" && zip -r9 "$OUT_ZIP" .)
else
  echo "ERROR: Neither python3 nor zip found to create archive." >&2
  exit 1
fi

(cd "$DIST_DIR" && sha256sum "$(basename "$OUT_ZIP")" > "$(basename "$OUT_ZIP").sha256")
cat "$OUT_ZIP.sha256"
echo "=== Build Succeeded: $OUT_ZIP ==="
