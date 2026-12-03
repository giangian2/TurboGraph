#!/usr/bin/env bash
# Larger and more varied graphs for PRD-MST vs ECL-MST, in .egr under res/mst/egr.
# Run from the project root after tools/prd_build.sh; files already present are kept.
#
#   tools/prd_graphs_more.sh          synthetic 64-128M edges + LiveJournal, Hollywood, USA roads (random weights)
#   HUGE=1 tools/prd_graphs_more.sh   also europe_osm (54M), indochina-2004 (~150M), uk-2002 (~260M edges),
#                                     real topologies with random weights (fast to prepare)
#   BIG=1 tools/prd_graphs_more.sh    also Indochina-2004 (151M edges, hubs of degree 256k;
#                                     its Jaccard weights take a long time on one core)
#
# Sizes are chosen for a 24 GB GPU: PRD-MST -m msf keeps five 16-byte copies of the edge
# list (~10 GB at 128M edges), ECL-MST about 48 bytes per edge.
# Weights: synthetic graphs uniform random ints; SNAP/SuiteSparse graphs the Jaccard
# distance of the neighbourhoods (bench/jaccard.h); the -rw graphs uniform random ints.
# Prints the names of the graphs it prepared, one per line, at the end.
set -euo pipefail

D=res/mst/egr
RAW=res/mst/raw
BIN=res/mst/bin_real
mkdir -p "$D" "$RAW" "$BIN"
NAMES=()

gen() { # name args...
    [[ -s "$D/$1.egr" ]] || { echo "generating $1"; bin/gen_egr "$D/$1.egr" "${@:2}"; }
    NAMES+=("$1")
}
fetch() { # url -> raw path
    local raw="$RAW/$(basename "$1")"
    [[ -s "$raw" ]] || { echo "fetching $(basename "$1")" >&2
        curl -fsSL --retry 3 -o "$raw.part" "$1" && mv "$raw.part" "$raw" || { rm -f "$raw.part"; return 1; }; }
    echo "$raw"
}

# --- synthetic, 64-128M edges -------------------------------------------------------
gen grid2d-8k     grid2d 8000 8000      # 64M vertices, 128M edges, m/n 2
gen rgg-16m-d8    rgg 16000000 8        # 64M edges, m/n 4
gen rgg-4m-d32    rgg 4000000 32        # 64M edges, m/n 16
gen rgg-1m-d128   rgg 1000000 128       # 64M edges, m/n 64
gen er-4m-d32     er 4000000 32         # 64M edges, m/n 16, no locality
gen er-1m-d128    er 1000000 128        # 64M edges, m/n 64
gen rmat-s22      rmat 22 16            # Graph500 R-MAT, 4M vertices, power-law degrees
gen rmat-s23      rmat 23 16            # 8M vertices

# --- real ---------------------------------------------------------------------------
snap() { # name url (gzipped edge list)
    local raw; raw=$(fetch "$2")
    [[ -s "$BIN/$1.bin" ]] || { echo "Jaccard weights for $1"; zcat "$raw" | bin/snap_to_bin "$BIN/$1.bin"; }
    gen "real-$1" bin "$BIN/$1.bin"
}
mtx() { # name url (SuiteSparse tar.gz) inner .mtx path
    local raw; raw=$(fetch "$2")
    [[ -s "$BIN/$1.bin" ]] || { echo "Jaccard weights for $1";
        tar -xzOf "$raw" "$3" | grep -v '^%' | tail -n +2 | bin/snap_to_bin "$BIN/$1.bin"; }
    gen "real-$1" bin "$BIN/$1.bin"
}

snap lj "https://snap.stanford.edu/data/bigdata/communities/com-lj.ungraph.txt.gz"
mtx hollywood "https://sparse.tamu.edu/MM/LAW/hollywood-2009.tar.gz" "hollywood-2009/hollywood-2009.mtx"

# the USA road network of the 9th DIMACS challenge (24M vertices, 29M edges): its travel
# distances are no longer online (diag.uniroma1.it answers 404), so the SuiteSparse copy
# of the topology with random weights is used instead (real-usa-road-rw, below). An empty
# real-usa-road.egr left by an earlier version of this script is removed.
if [[ -f "$D/real-usa-road.egr" && $(stat -c %s "$D/real-usa-road.egr") -lt 1000 ]]; then rm -f "$D/real-usa-road.egr"; fi

if [[ -n "${BIG:-}" ]]; then
    mtx indochina "https://sparse.tamu.edu/MM/LAW/indochina-2004.tar.gz" "indochina-2004/indochina-2004.mtx"
fi

# --- real topologies with random uniform weights --------------------------------------
# Jaccard weights on web crawls with hubs of degree 10^5-10^6 take hours on one core, so
# these keep the real structure and draw the weights uniformly (as MST papers do for
# unweighted inputs). PRD-MST -m msf may not fit 24 GB on uk-2002 (~260M edges): its
# column then reads FAIL, the other configurations still run.
rw() { # name url inner-mtx
    local raw; raw=$(fetch "$2") || { echo "$1 not available, skipped"; return 0; }
    [[ -s "$D/real-$1-rw.egr" ]] || { echo "generating real-$1-rw";
        tar -xzOf "$raw" "$3" | grep -v '^%' | tail -n +2 | bin/gen_egr "$D/real-$1-rw.egr" pairs -; }
    NAMES+=("real-$1-rw")
}
rw usa-road "https://sparse.tamu.edu/MM/DIMACS10/road_usa.tar.gz" "road_usa/road_usa.mtx"
if [[ -n "${HUGE:-}" ]]; then
    rw europe-osm "https://sparse.tamu.edu/MM/DIMACS10/europe_osm.tar.gz" "europe_osm/europe_osm.mtx"
    rw indochina  "https://sparse.tamu.edu/MM/LAW/indochina-2004.tar.gz" "indochina-2004/indochina-2004.mtx"
    rw uk-2002    "https://sparse.tamu.edu/MM/LAW/uk-2002.tar.gz" "uk-2002/uk-2002.mtx"
fi

echo "--- graphs ready:"
printf '%s\n' "${NAMES[@]}"
