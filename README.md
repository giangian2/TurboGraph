# MST evaluation: per-star K-minimum buffers against Filter-Kruskal

Single-threaded CPU code for one question: can Kruskal be made faster by
working **per star** (the edges grouped by source vertex) and keeping, for
every star, only its **K lightest edges** in an insertion-sorted buffer?

On paper the answer is yes on dense graphs and on graphs with hubs. In
practice the per-star variant does about as much work as Filter-Kruskal but
is slower because of memory locality: Filter-Kruskal streams through contiguous
arrays, while K-best jumps between stars in heap order which the
hardware prefetcher cannot follow. The paper is in [`docs/paper/`](docs/paper/).

## Algorithms

All of them are in `src/mst.c`, API in `include/Mst.h`. They take the same
edge list (each edge once, `u < v`) and return the same forest.

| Function | Algorithm |
|---|---|
| `graph_mst_kruskal` | Kruskal, full quicksort then one pass |
| `graph_mst_quick_kruskal` | qKruskal: incremental quicksort (Navarro, Paredes) |
| `graph_mst_quick_star_kruskal` | one incremental quicksort per star, minima merged by a d-ary heap |
| `graph_mst_filter_star_kruskal` | Filter-Kruskal as published (Osipov, Sanders, Singler 2009) |
| `graph_mst_kbest_star_kruskal` | **K-best**: K lightest edges per star, insertion sort, heap of star heads, lazy refills |
| `graph_mst_prim` | Prim, 4-ary heap with decrease-key, on a CSR (`GRAPH_STAR`) built by the caller |

The star-grouped variants take a `StarEdgeList`, the others any `EdgeList`
(`include/Graph.h`).

## Build and run

```sh
make OPT=-O2                     # library + bin/mst_suite
make suite                       # every variant on every synthetic family, checked against Kruskal
make suite SUITE="jsbm 5"        # only the cases whose name contains jsbm, best of 5
make big                         # large graphs (10M - 151M edges)
make big BIG="hub/ 3 filter,kbest" BIGFLAGS="-DKB_K=8"
```

## Graphs

```sh
tools/fetch_mst_graphs.sh        # real graphs (SNAP), into res/mst/ (ignored by git)
tools/fetch_mst_graphs.sh big    # also Orkut, Hollywood, Indochina and large DC-SBM graphs
tools/gen_mst_grid.sh            # DC-SBM grid: degree and hub strength, one at a time
```

Unweighted graphs get Jaccard-distance weights (`bench/jaccard.h`).

## Experiments for the paper

```sh
tools/full_bench.sh all          # robust, big, grid, engineering
RUNS=7 CORE=2 OUT=results/my-run tools/full_bench.sh big
```

Every timed run is appended to `OUT/<experiment>.csv` (`bench/record.h`),
with the machine description in `OUT/meta.txt`. The analysis notebook reads
these CSVs and draws the comparison charts.

## Layout

```
src/mst.c, src/mst_internal.h   the six MST algorithms
src/graph.c list.c star_impl.c matrix_impl.c importer.c   graph representations, DOT import
include/                        public API, single-header quicksort, d-ary heap, union-find
bench/                          mst_suite.c (synthetic + small real), mst_big.c (large), record.h (CSV)
tools/                          graph download, generators, full_bench.sh
docs/paper/                     LaTeX sources of the paper
```

## License

See [LICENSE](LICENSE).
