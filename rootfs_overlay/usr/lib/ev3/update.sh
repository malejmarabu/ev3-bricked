#!/bin/sh
# Prepares an update of the system that a computer has sent into /.update. PID 1 installs
# it at the next start, see system/native/src/update.c.
#   update.sh check    unpacks and checks the files, then everything is ready
#   update.sh cancel   throws the update away
cd / || exit 1
case "$1" in
check)
    [ -s /.update/plan ] || { echo "there is no update"; exit 1; }
    [ ! -e /.update/state ] || { echo "an update waits for a restart"; exit 1; }
    cd /.update/files || exit 1
    bad=0
    for f in *.gz; do
        [ -e "$f" ] || continue
        gunzip -f "$f" || { rm -f "$f" "${f%.gz}"; bad=1; }
    done
    for name in $(grep '^[FCB] ' /.update/plan | sed 's/^[FC] [0-7]* //; s/^B //; s/ .*//' | sort -u); do
        if [ "$(sha256sum "$name" 2>/dev/null)" != "$name  $name" ]; then
            echo "damaged: $name"
            rm -f "$name"
            bad=1
        fi
    done
    [ $bad = 0 ] || { sync; exit 1; }
    # the first program of the new version must be able to run
    init=$(sed -n 's/^[FC] [0-7]* \([0-9a-f]*\) [0-9]* sbin\/init$/\1/p' /.update/plan)
    if [ -n "$init" ]; then
        chmod 755 "$init"
        "./$init" --check || { echo "the new system cannot run on this brick"; exit 1; }
    fi
    rm -rf /.update/old /.update/failed
    sync
    echo ready > /.update/state.new && sync && mv /.update/state.new /.update/state && sync
    ;;
cancel)
    grep -q '^ready' /.update/state 2>/dev/null || [ ! -e /.update/state ] || { echo "it is being installed"; exit 1; }
    rm -f /.update/state
    rm -rf /.update
    ;;
*)
    echo "usage: $0 check|cancel"
    exit 2
    ;;
esac
