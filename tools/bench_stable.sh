#!/usr/bin/env bash
# Stable runs of bench/mst_big.c: one process per graph, pinned to one core,
# so the large graphs do not share memory pressure and the scheduler does not
# move the run between cores. Prints only the result lines.
#
#   tools/bench_stable.sh <tag> "<BIGFLAGS>" <runs> <variants> <graph>...
#   tools/bench_stable.sh k3t2 "" 7 filter,hybrid hub/indochina real/gplus-ego
#
# CORE picks the cores (default 2; e.g. CORE=0-3 for Borůvka on several threads),
# MST_THREADS its threads.
#
# The binary is built once per tag (bin/mst_big_<tag>) with BIGFLAGS compiled
# into src/mst.c and src/mst_parallel.c, so several configurations can be compared side by side.
set -euo pipefail

tag=$1 flags=$2 runs=$3 variants=$4
shift 4
core=${CORE:-2}

make --no-print-directory OPT=-O2 bin/libgraph.a >/dev/null
objs=$(ls build/*.o | grep -v -e "/mst.o" -e "/mst_parallel.o")
gcc -std=c11 -Wall -Wextra -g -pthread -Iinclude -O2 $flags -DBIGFLAGS="\"$flags\"" \
    bench/mst_big.c src/mst.c src/mst_parallel.c $objs -lm -o "bin/mst_big_$tag"

for graph in "$@"; do
    taskset -c "$core" "bin/mst_big_$tag" "$graph" "$runs" "$variants" |
        grep -E "^[a-z]+/|^  [a-z-]+ [0-9]|DIFFER" | sed "s/^/[$tag] /"
done
