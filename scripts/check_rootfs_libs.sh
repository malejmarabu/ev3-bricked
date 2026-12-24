#!/usr/bin/env bash
set -eo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="${1:-$(cd "$SCRIPT_DIR/../build/rootfs_staging" && pwd)}"

if [[ ! -d "$ROOT" ]]; then
    echo "ERROR: Target rootfs directory not found: $ROOT"
    exit 1
fi

fail=0
while IFS= read -r elf; do
  libs=$(readelf -d "$elf" 2>/dev/null | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p')
  for lib in $libs; do
    found=0
    for dir in "$ROOT/lib" "$ROOT/usr/lib" \
               "$ROOT/home/root/bricked/lib" \
               "$ROOT/home/root/bricked/ejre1.8.0_211/lib/arm" \
               "$ROOT/home/root/bricked/ejre1.8.0_211/lib/arm/jli" \
               "$ROOT/home/root/bricked/ejre1.8.0_211/lib/arm/client"; do
      if [ -e "$dir/$lib" ]; then
        found=1
        break
      fi
    done
    if [ $found -eq 0 ]; then
      echo "MISSING: $(basename "$elf") ($elf) needs $lib"
      fail=1
    fi
  done
done < <(find "$ROOT" -type f -exec sh -c 'readelf -h "$1" 2>/dev/null | grep -q "ELF" && echo "$1"' _ {} \;)

echo "Rootfs library integrity status: fail=$fail"
exit $fail
