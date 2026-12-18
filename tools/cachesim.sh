#!/usr/bin/env bash
# Cache simulation of Filter-Kruskal and K-best (callgrind), with and without
# the simulated hardware prefetcher (--simulate-hwpref), and of qKruskal with
# it, on mst_suite cases.
# Run from the project root:
#
#   tools/cachesim.sh                                   the cases of the paper
#   OUT=results/my-run tools/cachesim.sh jsbm/dense-40k
#
# Writes OUT/callgrind/<case>-<variant>-pref<yes|no>.out and appends the
# totals to OUT/callgrind.csv. Slow: callgrind with cache simulation runs
# ~50-100x slower than native; the jobs run 3 at a time, not
# pinned: the counts do not depend on the core.
#
# CACHE sets the simulated geometry. Left empty, valgrind reads it from the
# host CPU, which is wrong on some of them: on an AMD EPYC 9124 it takes the
# L3 of all four CCDs (64 MiB) as one direct-mapped cache. The simulation does
# not depend on the machine it runs on, so a target can be given explicitly:
#
#   CACHE="--I1=32768,8,64 --D1=32768,8,64 --LL=16777216,16,64" \
#       tools/cachesim.sh                     Zen 4: one CCD of L3, 16-way
set -euo pipefail

OUT=${OUT:-results/$(hostname -s)-$(date +%Y%m%d)}
CACHE=${CACHE:-}
mkdir -p "$OUT/callgrind"
make --no-print-directory OPT=-O2 bin/mst_suite >/dev/null

[[ $# -eq 0 ]] && set -- jsbm/dense-40k real/twitter-ego powerlaw/mid

job() { # case variant function prefetch
    local tag
    tag="$(echo "$1" | tr / _)-$2-pref$4"
    valgrind --tool=callgrind --cache-sim=yes --branch-sim=yes $CACHE \
        --simulate-hwpref="$4" --toggle-collect="$3" \
        --callgrind-out-file="$OUT/callgrind/$tag.out" bin/mst_suite "$1" 1 "$2" \
        >"$OUT/callgrind/$tag.log" 2>&1
}

for c in "$@"; do
    job "$c" filter graph_mst_filter_star_kruskal no &
    job "$c" kbest graph_mst_kbest_star_kruskal no &
    job "$c" filter graph_mst_filter_star_kruskal yes &
    wait
    job "$c" kbest graph_mst_kbest_star_kruskal yes &
    job "$c" quick graph_mst_quick_kruskal yes &
    wait
done

# totals of every profile, one row each
python3 -I - "$OUT" <<'PY'
import glob, os, sys
out = sys.argv[1]
rows = []
for f in sorted(glob.glob(os.path.join(out, "callgrind", "*.out"))):
    ev = tot = None
    for line in open(f):
        if line.startswith("events:"):
            ev = line.split()[1:]
        elif line.startswith(("totals:", "summary:")):
            tot = line.split()[1:]
    if ev and tot:
        case, variant, pref = os.path.basename(f)[:-4].rsplit("-", 2)
        rows.append([case.replace("_", "/", 1), variant, pref[4:]] + tot)
with open(os.path.join(out, "callgrind.csv"), "w") as w:
    w.write(",".join(["graph", "variant", "hwpref"] + ev) + "\n")
    for r in rows:
        w.write(",".join(r) + "\n")
print(f"{len(rows)} profiles -> {out}/callgrind.csv")
PY
