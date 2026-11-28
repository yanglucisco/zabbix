#!/usr/bin/env bash
#
# Builds zbxcpu.dll (JNI) and zbxcpu_test.exe with MinGW-w64 gcc.
# Run from anywhere:  bash cpu-native/build-mingw.sh
#
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ROOT_W="$(cygpath -m "$ROOT")"
OUT="$ROOT/cpu-native/build"
OBJ="$OUT/obj"
JAVA_HOME="${JAVA_HOME:-E:/java/jdk-17.0.0.1}"
JAVA_HOME_W="$(cygpath -m "$JAVA_HOME" 2>/dev/null || echo "$JAVA_HOME")"

mkdir -p "$OBJ"

DEFS="-DUNICODE -D_UNICODE -DHAVE_STDINT_H=1 \
      -DHAVE_IPV6 -DHAVE_WINLDAP_H -DHAVE_ASSERT_H -DHAVE___VA_ARGS__=1"

INC="-I$ROOT_W/include \
     -I$ROOT_W/include/common \
     -I$ROOT_W/build/win32/include/common \
     -I$ROOT_W/src/libs/zbxsysinfo \
     -I$ROOT_W/src/libs/zbxsysinfo/common \
     -I$ROOT_W/src/libs/zbxsysinfo/win32 \
     -I$ROOT_W/src/libs/zbxsysinfo/win32/perfstat \
     -I$JAVA_HOME_W/include \
     -I$JAVA_HOME_W/include/win32"

CFLAGS="-O2 -Wall -Wno-unused-parameter -Wno-unknown-pragmas -Wno-format -Wno-unused-but-set-variable -Wno-switch $DEFS $INC -include $ROOT_W/cpu-native/zbxcpu_prelude.h"
LIBS="-lpdh -lpsapi -lws2_32 -ladvapi32 -liphlpapi -luuid -lole32 -loleaut32 -lshlwapi"
EXTRA_LIBS="-static -static-libgcc"

SOURCES=(
  "$ROOT_W/cpu-native/zbxcpu.c"
  "$ROOT_W/cpu-native/zbx_shims.c"
  "$ROOT_W/cpu-native/zbxcpu_jni.c"
  "$ROOT_W/src/libs/zbxsysinfo/common/stats.c"
  "$ROOT_W/src/libs/zbxsysinfo/common/cpustat.c"
  "$ROOT_W/src/libs/zbxsysinfo/win32/perfstat/perfstat.c"
  "$ROOT_W/src/libs/zbxsysinfo/win32/cpu.c"
  "$ROOT_W/src/libs/zbxwin32/perfmon.c"
  "$ROOT_W/src/libs/zbxcommon/misc.c"
  "$ROOT_W/src/libs/zbxcommon/common_str.c"
  "$ROOT_W/src/libs/zbxcommon/common_log.c"
  "$ROOT_W/src/libs/zbxcommon/components_strings_representations.c"
  "$ROOT_W/src/libs/zbxcommon/setproctitle.c"
  "$ROOT_W/src/libs/zbxstr/str.c"
  "$ROOT_W/src/libs/zbxnum/num.c"
  "$ROOT_W/src/libs/zbxalgo/vector.c"
  "$ROOT_W/src/libs/zbxalgo/algodefs.c"
  "$ROOT_W/src/libs/zbxmutexs/mutexs.c"
  "$ROOT_W/src/libs/zbxtime/time.c"
  "$ROOT_W/src/libs/zbxthreads/threads.c"
)

OBJECTS=()
for src in "${SOURCES[@]}"; do
  name="$(basename "$src" .c)"
  # keep object names unique across directories
  case "$src" in
    */perfstat/perfstat.c) name="perfstat_perfstat" ;;
    */win32/cpu.c)         name="win32_cpu" ;;
    */common/stats.c)      name="common_stats" ;;
    */common/cpustat.c)    name="common_cpustat" ;;
  esac
  obj="$OBJ/$name.o"
  OBJECTS+=("$obj")
  echo "CC  $name"
  if ! gcc $CFLAGS -c "$src" -o "$obj"; then
    echo "FAILED: $src" >&2
    exit 1
  fi
done

echo "LINK zbxcpu.dll"
gcc -shared -o "$OUT/zbxcpu.dll" "${OBJECTS[@]}" $LIBS \
    $EXTRA_LIBS -Wl,--export-all-symbols || exit 1

echo "CC  test_zbxcpu"
gcc $CFLAGS -c "$ROOT_W/cpu-native/test_zbxcpu.c" -o "$OBJ/test_zbxcpu.o" || exit 1
echo "LINK zbxcpu_test.exe"
gcc -o "$OUT/zbxcpu_test.exe" "$OBJ/test_zbxcpu.o" "${OBJECTS[@]}" $LIBS $EXTRA_LIBS || exit 1

echo "BUILD OK: $OUT/zbxcpu.dll"
