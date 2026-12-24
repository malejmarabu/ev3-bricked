#!/usr/bin/env bash
# Builds the Java API and the sample programs.
#
# usage: build_java.sh <output directory>
#
#   bricked.jar  the API, packages dev.bricked.*
#   samples/     sample programs
set -euo pipefail

out="$(mkdir -p "${1:?output directory}" && cd "$1" && pwd)"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
work="$out/work"
rm -rf "$work" "$out"/*.jar "$out/samples"; mkdir -p "$work"/{api,samples} "$out/samples"
compile=(javac --release 8 -Xlint:-options -nowarn -encoding UTF-8 -g:source,lines)

# the native functions are the same as in Python
python3 "$here/libev3core/bindings/generate.py" "$here/libev3core/include/ev3/c_api.h" "$work/generated" > /dev/null
{ find "$here/ev3classes/src" -name '*.java'; echo "$work/generated/Core.java"; } > "$work/api.txt"
"${compile[@]}" -d "$work/api" @"$work/api.txt"

# Not compressed: the brick reads them faster than it would unpack them.
jar cf0 "$out/bricked.jar" -C "$work/api" .

# Every sample has only the classes that it needs. The folder original has the
# samples that came with leJOS.
samples="$here/java_samples/src"
sample() { # sample <source>
    local class="${1#"$samples"/}" name; class="${class%.java}"; name="${class#dev/bricked/samples/}"
    "${compile[@]}" -cp "$work/api" -sourcepath "$samples" -d "$work/samples/$name" "$1"
    mkdir -p "$(dirname "$out/samples/$name")"
    jar cfe "$out/samples/$name.jar" "${class//\//.}" -C "$work/samples/$name" .
}
jobs=()
while read -r source; do
    sample "$source" & jobs+=($!)
    [[ ${#jobs[@]} -lt 8 ]] || { wait "${jobs[0]}"; jobs=("${jobs[@]:1}"); }
done < <(grep -rl 'void main(' "$samples" | sort)
for job in "${jobs[@]}"; do wait "$job"; done
rm -rf "$work"
