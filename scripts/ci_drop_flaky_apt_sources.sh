#!/usr/bin/env bash
# GitHub ubuntu runners ship packages.microsoft.com / azure-cli apt sources.
# When that CDN returns 403 (or unsigned InRelease), every apt-get update fails
# — including jurplel/install-qt-action's Install Linux system dependencies.
# EMStudio does not need those repos; drop them before any apt work.
set -euo pipefail

if [[ ! -d /etc/apt/sources.list.d ]]; then
  exit 0
fi

sudo find /etc/apt/sources.list.d -maxdepth 1 -type f \
  \( -iname '*microsoft*' -o -iname '*azure*' -o -iname '*msprod*' \) \
  -print -delete 2>/dev/null || true

# Catch any leftover list snippets that still point at the CDN.
mapfile -t hits < <(grep -lR 'packages.microsoft.com' /etc/apt/sources.list.d 2>/dev/null || true)
if ((${#hits[@]})); then
  sudo rm -f "${hits[@]}"
fi

exit 0
