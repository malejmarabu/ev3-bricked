# How long a program starts; /jtest/options has JVM options to compare.
measure() { # measure <options> <arguments>
	a=$(cut -d' ' -f1 /proc/uptime)
	for i in 1 2 3 4 5; do EXTRA_JVM_OPTS="$1" jrun -cp /jtest/classes Start $2; done
	b=$(cut -d' ' -f1 /proc/uptime)
	echo "INFO  start ${2:-with the API} $1: $(echo "$b $a" | awk '{print int(($1 - $2) * 200)}') ms"
}
jrun -Xshare:on -version
measure "" empty
measure ""
[ ! -f /jtest/options ] || while read -r o; do measure "$o"; done < /jtest/options
