#!/usr/bin/env bash
# Generates the hub family of bench/mst_big.c (tools/gen_mst_hubs.c): 3M
# ordinary vertices in groups with 20 inside edges per vertex, and 50 hubs of
# degree 50k whose neighbourhood is gamma groups, chained (link) or not.
# Run from the project root:
#
#   tools/gen_mst_hubs.sh
#
# Output in res/mst/hubs (ignored by git); files already present are kept.
set -euo pipefail

OUT=res/mst/hubs
mkdir -p "$OUT"
make --no-print-directory bin/gen_mst_hubs

gen() { # name group gamma link weights
    [[ -s "$OUT/$1.bin" ]] || bin/gen_mst_hubs "$OUT/$1.bin" 3000000 "$2" 20 50 "$3" "$4" "$5"
}

# one group per hub: the neighbourhood is connected before the hub edges come
gen d50k-g1        50000    1 0 j
# 10 and 1000 groups per hub, without and with a chain of light edges between them
gen d50k-g10       5000    10 0 j
gen d50k-g10-link  5000    10 2 j
gen d50k-g1000     50     1000 0 j
gen d50k-g1000-link 50    1000 2 j
# the same structure as g1, weights independent of it
gen d50k-g1-unif   50000    1 0 u
