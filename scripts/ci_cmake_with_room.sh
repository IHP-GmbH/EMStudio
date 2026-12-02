#!/usr/bin/env bash
# Configure + build EMStudio with required ROOM (CI and local smoke).
# Env:
#   EMSTUDIO_ROOM_SOURCE_DIR  — Room checkout (default: $GITHUB_WORKSPACE/.deps/Room)
#   EMSTUDIO_BUILD_TESTS      — ON/OFF (default OFF for portable jobs)
#   EMSTUDIO_ENABLE_COVERAGE  — ON/OFF (default OFF)
# Args:
#   $1  build dir (default: build)
#   $2  optional: "configure-only" to skip build
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${ROOT}"

BUILD_DIR="${1:-build}"
MODE="${2:-build}"
ROOM_SRC="${EMSTUDIO_ROOM_SOURCE_DIR:-${GITHUB_WORKSPACE:-${ROOT}}/.deps/Room}"
BUILD_TESTS="${EMSTUDIO_BUILD_TESTS:-OFF}"
COVERAGE="${EMSTUDIO_ENABLE_COVERAGE:-OFF}"

if [[ ! -f "${ROOM_SRC}/CMakeLists.txt" ]]; then
  echo "ROOM checkout missing: ${ROOM_SRC}" >&2
  echo "Checkout IHP-GmbH/Room into .deps/Room or set EMSTUDIO_ROOM_SOURCE_DIR." >&2
  exit 1
fi

CMAKE_ARGS=(
  -S "${ROOT}"
  -B "${BUILD_DIR}"
  -DCMAKE_BUILD_TYPE=Release
  -DEMSTUDIO_ENABLE_COVERAGE="${COVERAGE}"
  -DEMSTUDIO_BUILD_TESTS="${BUILD_TESTS}"
  -DEMSTUDIO_ROOM_SOURCE_DIR="${ROOM_SRC}"
  -DROOM_BUILD_TESTS=OFF
  -DROOM_BUILD_OAS_TESTS=OFF
  -DROOM_BUILD_EXAMPLES=OFF
  -DROOM_BUILD_PYTHON=OFF
  -DROOM_BOOTSTRAP_CAPNP=ON
)

# MinGW: FindZLIB does not search the toolchain sysroot (same as Door fetch_room.cmd).
if command -v g++ >/dev/null 2>&1; then
  case "$(g++ -dumpmachine 2>/dev/null || true)" in
    *mingw*)
      gxx="$(command -v g++)"
      sysroot="$(cd "$(dirname "${gxx}")/../x86_64-w64-mingw32" 2>/dev/null && pwd || true)"
      if [[ -n "${sysroot}" && -f "${sysroot}/lib/libz.a" && -f "${sysroot}/include/zlib.h" ]]; then
        CMAKE_ARGS+=(
          "-DZLIB_INCLUDE_DIR=${sysroot}/include"
          "-DZLIB_LIBRARY=${sysroot}/lib/libz.a"
        )
        echo "Using MinGW zlib from ${sysroot}"
      fi
      CMAKE_ARGS+=(-G "MinGW Makefiles")
      ;;
    *)
      CMAKE_ARGS+=(-G "Unix Makefiles")
      ;;
  esac
else
  CMAKE_ARGS+=(-G "Unix Makefiles")
fi

# Cap'n Proto "make check" is flaky/slow on CI images; Room respects this env.
export CAPNP_SKIP_CHECK="${CAPNP_SKIP_CHECK:-1}"

echo "Configuring EMStudio with ROOM=${ROOM_SRC} (CAPNP_SKIP_CHECK=${CAPNP_SKIP_CHECK})"
cmake "${CMAKE_ARGS[@]}"

# Sanity: ROOM must have been enabled (status line + link libraries).
if ! grep -Rqs "EMSTUDIO_HAS_ROOM=1" "${BUILD_DIR}/CMakeFiles/EMStudio.dir" 2>/dev/null \
   && ! grep -qs "EMSTUDIO_HAS_ROOM" "${BUILD_DIR}/compile_commands.json" 2>/dev/null; then
  # flags.make / defines.rsp appear after first generate; also check CMakeCache for room path
  if ! grep -qs "EMSTUDIO_ROOM_SOURCE_DIR:PATH=${ROOM_SRC}" "${BUILD_DIR}/CMakeCache.txt" \
     && ! grep -qs "EMSTUDIO_ROOM_SOURCE_DIR:PATH=" "${BUILD_DIR}/CMakeCache.txt"; then
    echo "WARNING: could not confirm EMSTUDIO_ROOM_SOURCE_DIR in cache yet" >&2
  fi
fi
grep -E "EMSTUDIO_ROOM_SOURCE_DIR" "${BUILD_DIR}/CMakeCache.txt" || true

if [[ "${MODE}" == "configure-only" ]]; then
  exit 0
fi

echo "Building EMStudio..."
cmake --build "${BUILD_DIR}" --target EMStudio -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"

# Locate binary
BIN=""
for p in \
  "${BUILD_DIR}/EMStudio" \
  "${BUILD_DIR}/EMStudio.exe" \
  "${BUILD_DIR}/Release/EMStudio.exe" \
  "${BUILD_DIR}/release/EMStudio.exe"
do
  if [[ -f "${p}" ]]; then
    BIN="${p}"
    break
  fi
done
if [[ -z "${BIN}" ]]; then
  echo "EMStudio binary not found under ${BUILD_DIR}" >&2
  find "${BUILD_DIR}" -maxdepth 3 -iname 'EMStudio*' -type f | head
  exit 1
fi
echo "EMSTUDIO_BIN=${BIN}"
# Export for subsequent GitHub Actions steps when sourced via GITHUB_ENV
if [[ -n "${GITHUB_ENV:-}" ]]; then
  echo "EMSTUDIO_BIN=${BIN}" >> "${GITHUB_ENV}"
fi
