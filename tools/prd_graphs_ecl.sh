#!/usr/bin/env bash
# The 17 input graphs of the ECL-MST paper (Fallin, Gonzalez, Seo, Burtscher, SC'23, Table 2),
# taken as .egr from the ECLgraph page, plus real graphs with extreme hubs, in .egr under res/mst/egr.
# Run from the project root after tools/prd_build.sh; files already present are kept.
#
#   tools/prd_graphs_ecl.sh             the ECL-MST set (ecl-*) and the hub set (hub-*)
#   ONLY=ecl tools/prd_graphs_ecl.sh    only the ECL-MST set
#   ONLY=hub tools/prd_graphs_ecl.sh    only the hub set
#
# ECL-MST set: 8 of the 17 files carry weights (2d-2e20, internet, kron_g500-logn21, r4-2e23,
# rmat16, rmat22, USA-road-d.NY, USA-road-d.USA); they are kept, so on those graphs both codes
# see the very inputs of the paper. The other 9 have no weights and get random uniform ones,
# as the paper did ("for unweighted graphs, we inserted random weights"; its draw is not
# published). Several of them are not connected (MSF): amazon0601, as-skitter, cit-Patents,
# in-2004, kron_g500-logn21, rmat16, rmat22, soc-LiveJournal1.
# The page also has uk-2002, which is not in the paper's table: it is real-uk-2002-rw of
# prd_graphs_more.sh (HUGE=1).
#
# Hub set: real topologies whose largest degree is far above the others, where a vertex-centric
# scan of the CSR (ECL-MST's initWL, one warp per vertex) runs long on one warp, as on
# wiki-topcats. Random uniform weights (gen_egr pairs).
#
# Download: ~4 GB for the ECL set (kron_g500-logn21 1.5 GB), ~0.5 GB for the hub set.
# Prints the names of the graphs it prepared, one per line, at the end.
set -euo pipefail

D=res/mst/egr
RAW=res/mst/raw
mkdir -p "$D" "$RAW"
NAMES=()
[[ -x bin/gen_egr ]] || { echo "bin/gen_egr missing: run tools/prd_build.sh"; exit 1; }
grep -q '"egr"' tools/gen_egr.c || { echo "tools/gen_egr.c without the egr input: git pull"; exit 1; }
[[ bin/gen_egr -nt tools/gen_egr.c ]] || { echo "bin/gen_egr older than tools/gen_egr.c: run tools/prd_build.sh"; exit 1; }

fetch() { # url -> raw path
    local raw="$RAW/$(basename "$1")"
    [[ -s "$raw" ]] || { echo "fetching $(basename "$1")" >&2
        curl -fsSL --retry 3 -o "$raw.part" "$1" && mv "$raw.part" "$raw" || { rm -f "$raw.part"; return 1; }; }
    echo "$raw"
}

# --- the ECL-MST paper set ------------------------------------------------------------
ECLURL=https://userweb.cs.txstate.edu/~burtscher/research/ECLgraph
ecl() { # name file
    local out="$D/ecl-$1.egr" raw
    if [[ ! -s "$out" ]]; then
        raw=$(fetch "$ECLURL/$2") || { echo "$2 not available, skipped"; return 0; }
        echo "generating ecl-$1"
        bin/gen_egr "$out" egr "$raw"
    fi
    NAMES+=("ecl-$1")
}
if [[ ${ONLY:-ecl} == ecl ]]; then
    ecl 2d-2e20          2d-2e20.sym.egr
    ecl amazon0601       amazon0601.egr
    ecl as-skitter       as-skitter.egr
    ecl citationCiteseer citationCiteseer.egr
    ecl cit-Patents      cit-Patents.egr
    ecl coPapersDBLP     coPapersDBLP.egr
    ecl delaunay_n24     delaunay_n24.egr
    ecl europe_osm       europe_osm.egr
    ecl in-2004          in-2004.egr
    ecl internet         internet.egr
    ecl kron_g500-logn21 kron_g500-logn21.egr
    ecl r4-2e23          r4-2e23.sym.egr
    ecl rmat16           rmat16.sym.egr
    ecl rmat22           rmat22.sym.egr
    ecl soc-LiveJournal1 soc-LiveJournal1.egr
    ecl USA-road-d.NY    USA-road-d.NY.egr
    ecl USA-road-d.USA   USA-road-d.USA.egr
fi

# --- real graphs with extreme hubs, random weights --------------------------------------
hub() { # name url inner-mtx
    local out="$D/hub-$1-rw.egr" raw
    if [[ ! -s "$out" ]]; then
        raw=$(fetch "$2") || { echo "$1 not available, skipped"; return 0; }
        echo "generating hub-$1-rw"
        tar -xzOf "$raw" "$3" | grep -v '^%' | tail -n +2 | bin/gen_egr "$out" pairs -
    fi
    NAMES+=("hub-$1-rw")
}
if [[ ${ONLY:-hub} == hub ]]; then
    # MAWI internet trace (18.5M vertices): one star holds most of the edges
    hub mawi      https://sparse.tamu.edu/MM/MAWI/mawi_201512012345.tar.gz  mawi_201512012345/mawi_201512012345.mtx
    # Wikipedia talk network: hubs of degree ~10^5 on 2.4M vertices
    hub wiki-talk https://sparse.tamu.edu/MM/SNAP/wiki-Talk.tar.gz          wiki-Talk/wiki-Talk.mtx
    # web crawls: eu-2005 (hubs ~7*10^4), wb-edu (9.8M vertices)
    hub eu-2005   https://sparse.tamu.edu/MM/LAW/eu-2005.tar.gz             eu-2005/eu-2005.mtx
    hub wb-edu    https://sparse.tamu.edu/MM/Gleich/wb-edu.tar.gz           wb-edu/wb-edu.mtx
    # dense co-authorship (m/n ~ 37, no extreme hub): the dense regime with a real topology
    hub coPapersCiteseer https://sparse.tamu.edu/MM/DIMACS10/coPapersCiteseer.tar.gz coPapersCiteseer/coPapersCiteseer.mtx
fi

for g in "${NAMES[@]}"; do bin/gen_egr "$D/$g.egr" stats; done
echo "--- graphs ready:"
printf '%s\n' "${NAMES[@]}"
