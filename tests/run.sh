#!/bin/sh
# Assembles every example, then runs the ones that have tests/<name>.out and
# compares their output. Input comes from tests/<name>.in if it exists.
# Usage: tests/run.sh   (after building bbx and bbxc in the repository root)
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
failed=0

for src in "$root"/examples/*.bbx; do
    name=$(basename "$src" .bbx)
    if ! "$root/bbxc" "$src" "$tmp/$name.bcx"; then
        echo "FAIL $name (assembly)"
        failed=1
        continue
    fi
    [ -f "$root/tests/$name.out" ] || continue

    input=/dev/null
    [ -f "$root/tests/$name.in" ] && input="$root/tests/$name.in"
    # run inside $tmp so examples that create files leave them there
    (cd "$tmp" && "$root/bbx" "$name.bcx" < "$input" > "$name.raw" 2>&1)
    tr -d '\r' < "$tmp/$name.raw" > "$tmp/$name.got"

    if cmp -s "$tmp/$name.got" "$root/tests/$name.out"; then
        echo "ok   $name"
    else
        echo "FAIL $name"
        diff "$root/tests/$name.out" "$tmp/$name.got" | head -20
        failed=1
    fi
done
exit $failed
