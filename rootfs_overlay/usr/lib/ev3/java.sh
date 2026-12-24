#!/bin/sh
# The Java runtime, which releases of the system do not have.
#   java.sh install <file.tar.gz>   replaces it by the one in the file (made by "ev3 java")
#   java.sh cache                   builds the archive of classes that makes Java start faster
home=/home/root/bricked
cd "$home" || exit 1

cache() {
    list=/tmp/java-classes
    { cat /usr/lib/ev3/java-classes.txt; unzip -l lib/bricked.jar | sed -n 's/.* \([^ ]*\)\.class$/\1/p'; } > $list
    # lib/arm in the Java of Oracle, lib/aarch32 in the one of Azul
    archive=$(dirname "$(readlink -f jre)"/lib/*/client/libjvm.so)/classes.jsa
    rm -f "$archive"
    java="$(readlink -f jre)/bin/java -Xbootclasspath/a:$home/lib/bricked.jar"
    # Java works without the archive too, it only starts slower.
    if ! { $java -Xshare:dump -XX:SharedClassListFile=$list && $java -Xshare:on -version; } > /tmp/java-cache.log 2>&1; then
        rm -f "$archive"
        echo "the archive of classes was not made, Java will start slower (/tmp/java-cache.log)"
    fi
    rm -f $list
    sync
}

case "$1" in
install)
    rm -rf ejre.new && mkdir ejre.new || exit 1
    if ! gunzip -c "$2" | tar -x -C ejre.new; then
        rm -rf ejre.new "$2"
        echo "the file is damaged or the card is full"
        exit 1
    fi
    rm -f "$2"
    if ! ejre.new/bin/java -version > /tmp/java-version 2>&1; then
        cat /tmp/java-version
        rm -rf ejre.new
        echo "this Java does not run on the brick, it needs the one for Linux ARM soft float"
        exit 1
    fi
    # the Java of Oracle has no libraries for a debugger
    [ -e ejre.new/lib/*/libjdwp.so ] || cp /usr/lib/ev3/jdwp/*.so ejre.new/lib/arm/ 2>/dev/null
    rm -f jre
    for old in ejre*; do [ "$old" = ejre.new ] || rm -rf "$old"; done
    mv ejre.new ejre && ln -s ejre jre && sync
    cache
    head -n 1 /tmp/java-version
    ;;
cache)
    [ -x jre/bin/java ] && cache
    ;;
*)
    echo "usage: $0 install <file.tar.gz> | cache"
    exit 2
    ;;
esac
