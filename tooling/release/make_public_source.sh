#!/usr/bin/env bash
# Rebuilds the public source folder (default C:/GrayDR-public) from the
# COMMITTED state (HEAD) of the private repository. Only tracked files are
# copied, so nothing uncommitted, no logs and no profiles can leak.
#
#   bash make_public_source.sh [target]
#
# The target's .git folder is kept; everything else is replaced. Review with
# "git -C <target> status" and commit there; publishing (push) is Brachius's yes.
set -euo pipefail

repo="C:/LUAScriptEngine"
here="$(cd "$(dirname "$0")" && pwd)"
target="${1:-C:/GrayDR-public}"

mkdir -p "$target"
find "$target" -mindepth 1 -maxdepth 1 ! -name .git -exec rm -rf {} +

# path-in-private-repo  ->  folder-in-public-repo
copy_tree() {
  local from="$1" to="$2"
  mkdir -p "$target/$to"
  git -C "$repo" archive --format=tar "HEAD:$from" | tar -x -C "$target/$to"
}
copy_tree "Codex/Work/graydr-engine-lab-source" "source"
copy_tree "Codex/Work/graydr-engine-lab-tooling" "tooling"
copy_tree "data" "data"

# Private working notes, AI instructions and raw game captures stay private.
rm -f "$target/source/AGENTS.md" "$target/source/ENGINE_HANDOFF.md" \
      "$target/source/ENGINE_STATUS.md"
rm -rf "$target/data/dragonrealms-xml-baselines" "$target/data/commandtap-baselines"
find "$target" -path "$target/.git" -prune -o \
     \( -name AGENTS.md -o -name CLAUDE.md -o -name HANDOFF.md \) -print -exec rm -f {} +

# Private-only features never ship (Brachius 2026-12-02): the wrayth-prime
# client-control priming stays on his PC only. Fails loudly if the code moved.
ruby "$here/strip_prime.rb" "$target/source"

# The public copy uses the GitHub name, never the owner's first name.
grep -rlIw --exclude-dir=.git "Brachius" "$target" | while IFS= read -r f; do
  sed -i 's/\bJosh\b/Brachius/g' "$f"
done

# Licenses.
cp "$here/LICENSE.txt" "$target/LICENSE"
cp "$here/THIRD-PARTY-NOTICES.txt" "$target/THIRD-PARTY-NOTICES.txt"
cp "$here/SCRIPTS-LICENSE.txt" "$target/source/deploy/common/scripts/LICENSE.txt"
cp "$here/PUBLIC-README.md" "$target/README.md"
mkdir -p "$target/licenses"
gcc="C:/LUAScriptEngine/Codex/Work/frostbite-tooling/Qt/Tools/mingw730_64/licenses"
cp "$gcc/gcc/COPYING" "$target/licenses/GPL-2.0.txt"
cp "$gcc/gcc/COPYING3" "$target/licenses/GPL-3.0.txt"
cp "$gcc/gcc/COPYING3.LIB" "$target/licenses/LGPL-3.0.txt"
cp "$repo/Lich reference/LICENSE" "$target/licenses/Lich-BSD-3-Clause.txt"

files=$(find "$target" -path "$target/.git" -prune -o -type f -print | wc -l)
echo "public-source|target=$target|files=$files|from=$(git -C "$repo" rev-parse --short HEAD)"
