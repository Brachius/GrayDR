#!/usr/bin/env bash
# Efficiency-audit tool: per-library Lua heap + load-time cost.
#
# Builds incremental copies of scripts/lib (files 1..k in load order) and runs
# EngineDevLab check-libraries against each, so the marginal heap and marginal
# wall-clock of every shared library file can be attributed.
#
# Usage: lib-cost-profile.sh <lib-dir> [repeats]
set -u
LIBDIR="${1:?lib dir}"
REPEATS="${2:-3}"
DEVLAB="C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-build/rebuild-0.1.64-devlab-release/engine-devlab-app/EngineDevLab.exe"
PROBE="C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-tooling/lua/library-memory-probe.lua"
export PATH="/c/LUAScriptEngine/Codex/work/frostbite-tooling/Qt/5.12.12/mingw73_64/bin:$PATH"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
mapfile -t FILES < <(ls "$LIBDIR"/*.lua | sort)

prev_kib=0
printf "%-32s %10s %10s %10s %8s\n" file cum_kib delta_kib ms_median bytes
mkdir -p "$WORK/lib"
for f in "${FILES[@]}"; do
  cp "$f" "$WORK/lib/"
  out="$("$DEVLAB" check-libraries --libraries "$(cygpath -m "$WORK/lib")" --probe "$PROBE" 2>&1)"
  kib="$(echo "$out" | tr "," "
" | grep lua-memory-kib | tr -dc "0-9." )"
  [ -z "$kib" ] && kib=0
  # timing: median of REPEATS runs
  times=()
  for _ in $(seq 1 "$REPEATS"); do
    s=$(date +%s%N)
    "$DEVLAB" check-libraries --libraries "$(cygpath -m "$WORK/lib")" >/dev/null 2>&1
    e=$(date +%s%N)
    times+=( $(( (e-s)/1000000 )) )
  done
  med=$(printf '%s\n' "${times[@]}" | sort -n | awk '{a[NR]=$1} END{print a[int((NR+1)/2)]}')
  delta=$(awk -v a="$kib" -v b="$prev_kib" 'BEGIN{printf "%.1f", a-b}')
  printf "%-32s %10s %10s %10s %8s\n" "$(basename "$f")" "$kib" "$delta" "$med" "$(stat -c%s "$f")"
  prev_kib="$kib"
done
