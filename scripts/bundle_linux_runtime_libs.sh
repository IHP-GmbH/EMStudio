#!/usr/bin/env bash
# Copy shared libraries needed by a staged Linux EMStudio bundle into <dist>/lib.
#
# Historically only Qt/ICU under QT_INSTALL_* were copied. After ROOM linking,
# Cap'n Proto (libcapnp*, libkj*) must ship too — otherwise ./EMStudio works when
# Door injects its own LD_LIBRARY_PATH, but fails from <prefix>/bin/EMStudio alone:
#   error while loading shared libraries: libcapnp-1.6-dev.so: cannot open ...
#
# Usage: bundle_linux_runtime_libs.sh <dist_dir> <binary> [extra .so ...]
# Env:   QT_PREFIX / QT_LIBS optional (default: qmake -query)

set -euo pipefail

if [[ $# -lt 2 ]]; then
  echo "Usage: $0 <dist_dir> <binary> [extra .so ...]" >&2
  exit 2
fi

DIST="$1"
shift
PRIMARY="$1"
shift

if [[ ! -d "${DIST}" ]]; then
  echo "ERROR: dist dir not found: ${DIST}" >&2
  exit 1
fi
if [[ ! -f "${PRIMARY}" ]]; then
  echo "ERROR: binary not found: ${PRIMARY}" >&2
  exit 1
fi

mkdir -p "${DIST}/lib"

QT_PREFIX="${QT_PREFIX:-$(qmake -query QT_INSTALL_PREFIX 2>/dev/null || true)}"
QT_LIBS="${QT_LIBS:-$(qmake -query QT_INSTALL_LIBS 2>/dev/null || true)}"

is_bundled_src() {
  local src="$1"
  local base
  base="$(basename "${src}")"
  case "${src}" in
    "${QT_PREFIX}"/*|"${QT_LIBS}"/*) return 0 ;;
  esac
  case "${base}" in
    libcapnp*|libkj*) return 0 ;;
  esac
  case "${src}" in
    */capnp-install/lib/*|*/capnp-install/*/lib/*|*/capnproto*/lib/*) return 0 ;;
  esac
  return 1
}

copy_soname() {
  local src="$1"
  [[ -n "${src}" && -e "${src}" ]] || return 0
  is_bundled_src "${src}" || return 0

  local base soname dest
  base="$(basename "${src}")"
  # Prefer ABI soname libfoo.so.N when present; keep odd names like libcapnp-1.6-dev.so.
  if [[ "${base}" =~ ^(lib.+\.so\.[0-9]+) ]]; then
    soname="${BASH_REMATCH[1]}"
  else
    soname="${base}"
  fi
  dest="${DIST}/lib/${soname}"
  [[ -e "${dest}" ]] && return 0
  cp -L "${src}" "${dest}"
}

collect_ldd() {
  local target="$1"
  [[ -f "${target}" ]] || return 0
  local lib
  while IFS= read -r lib; do
    copy_soname "${lib}"
  done < <(ldd "${target}" | awk '/=>/{print $3}')
}

collect_ldd "${PRIMARY}"
for extra in "$@"; do
  collect_ldd "${extra}"
done

if [[ -d "${DIST}/plugins" ]]; then
  while IFS= read -r -d '' plug; do
    collect_ldd "${plug}"
  done < <(find "${DIST}/plugins" -type f -name '*.so' -print0)
fi

# Closure: newly copied libs may need further Qt/ICU/capnp deps.
changed=1
while [[ "${changed}" -eq 1 ]]; do
  changed=0
  before="$(find "${DIST}/lib" -type f | wc -l)"
  while IFS= read -r -d '' so; do
    collect_ldd "${so}"
  done < <(find "${DIST}/lib" -type f -print0)
  after="$(find "${DIST}/lib" -type f | wc -l)"
  [[ "${after}" -gt "${before}" ]] && changed=1
done

echo "Bundled $(find "${DIST}/lib" -type f | wc -l) runtime libs into ${DIST}/lib"
