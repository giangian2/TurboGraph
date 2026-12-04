#!/usr/bin/env bash
# The base graphs of the PRD-MST benchmark in .egr under res/mst/egr, without running
# any benchmark: the 4-16M edge synthetic graphs and the SNAP graphs Pokec, wiki-topcats,
# gplus and Orkut (Jaccard weights). The same graphs tools/ec2_prd_bench.sh prepares.
# Run from the project root after tools/prd_build.sh; files already present are kept.
#
#   tools/prd_graphs_base.sh
#   SKIP_REAL=1 tools/prd_graphs_base.sh     synthetic graphs only (no SNAP download)
set -euo pipefail

D=res/mst/egr
mkdir -p "$D" res/mst/raw res/mst/bin_real
for b in gen_egr snap_to_bin; do [[ -x bin/$b ]] || { echo "bin/$b missing: run tools/prd_build.sh"; exit 1; }; done

gen() { [[ -s "$D/$1.egr" ]] || { echo "generating $1"; bin/gen_egr "$D/$1.egr" "${@:2}" >/dev/null; }; }
gen grid2d-2k     grid2d 2000 2000
gen rgg-4m-d8     rgg 4000000 8
gen rgg-1m-d32    rgg 1000000 32
gen rgg-250k-d128 rgg 250000 128
gen er-1m-d32     er 1000000 32
gen er-250k-d128  er 250000 128

if [[ -z "${SKIP_REAL:-}" ]]; then
    SNAP=https://snap.stanford.edu/data
    real() { # name url
        local raw="res/mst/raw/$(basename "$2")" bin="res/mst/bin_real/$1.bin"
        [[ -s "$raw" ]] || { echo "fetching $1"; curl -fsSL --retry 3 -o "$raw.part" "$2" && mv "$raw.part" "$raw"; }
        [[ -s "$bin" ]] || { echo "converting $1"; zcat "$raw" | bin/snap_to_bin "$bin"; }
        gen "real-$1" bin "$bin"
    }
    real pokec        "$SNAP/soc-pokec-relationships.txt.gz"
    real wiki-topcats "$SNAP/wiki-topcats.txt.gz"
    real gplus        "$SNAP/gplus_combined.txt.gz"
    real orkut        "$SNAP/bigdata/communities/com-orkut.ungraph.txt.gz"
fi
ls -la "$D"
