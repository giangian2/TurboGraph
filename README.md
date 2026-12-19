![TurboGraph logo](./res/TurboGraph_logo.svg)

# TurboGraph

**A high-performance graph algorithm engine written in C.**

TurboGraph is an engine for running graph algorithms fast: traversals,
connectivity, spanning forests today; shortest paths, centrality and more as
it grows. It keeps the graph in a compressed sparse row (CSR) layout, one
block of flat arrays that suits the CPU caches, and puts as little as
possible between the algorithm and the hardware. It is plain C11 with no
dependencies and no runtime.

It is a general-purpose engine, not a tool for one application. The same
core is meant to serve:

- **Graph algorithms.** A library of carefully engineered implementations,
  often several per problem, because the best one depends on the density, the
  degree distribution and the weights of the graph.
- **Graph analytics.** Connectivity, spanning forests, shortest paths and
  ranking over large graphs held in memory: road networks, social and web
  graphs, similarity graphs for clustering.
- **Graph databases and services.** A storage and compute layer that answers
  many queries at once while the graph is being updated.
- **Knowledge graphs for AI agents.** A repository becomes a graph of files,
  symbols, calls and dependencies that an agent can query for structure
  instead of re-reading the code. This is one application of the engine, not
  its purpose.

The direction is a CPU engine with **GPU algorithms in CUDA** on the same
CSR block, and **CSR snapshots swapped at run time**, so that the graph can
change without stopping the queries. Both are planned, not in this branch
yet: [Status](#status) says what works today, the [Roadmap](#roadmap) what
comes next.

---

## Why

Graph algorithms are limited by memory more than by arithmetic: most of the
time goes into fetching the next neighbor. Much of the common tooling,
especially on top of high-level languages, makes that worse:

- objects and dictionaries scatter the graph over millions of small heap
  allocations;
- traversals chase pointers across unrelated memory, and on modern hardware
  each cache miss costs more than the work done per edge;
- you are limited to the algorithms and representations the framework
  exposes.

TurboGraph takes the opposite approach. It treats memory layout and the cost
of every instruction in the inner loops as design decisions, not
afterthoughts.

### Why C

- **Close to the hardware.** The engine controls exactly how a graph sits in
  memory, which code the compiler can see and inline, and what stays in
  registers. Nothing runs behind your back: no garbage collector, no
  implicit bounds checks, no hidden dispatch.
- **No fight with the language.** The structures at the heart of the engine
  are raw by nature: position-independent blocks addressed by byte offsets,
  arrays reinterpreted in place, hand-written context switches. In Rust they
  would mean `unsafe` blocks everywhere, which gives up most of what the
  language offers while keeping its cost in complexity. In C they are simply
  the normal way to write code.
- **As portable as possible.** A C11 library with no dependencies can be
  built by almost every toolchain, on almost every platform, and embedded
  in almost every other language through a plain C ABI.
- **Ready for the browser.** The same sources are meant to compile to
  WebAssembly, so the engine can run client-side, in the browser, behind a
  public API (see the roadmap).

## Architecture

The engine is a stack of layers, each one built on those below it:

```
   applications      analytics, graph services, AI agents, your program
        |
   query engine      concurrent queries, snapshots, CSR swap        [planned]
        |
   algorithms        BFS, DFS, components     traversal.c
        |            spanning forests         mst.c
        |            CUDA kernels                                   [planned]
        |
   building blocks   lazy quicksort, d-ary heap, union-find, ...
        |
   graph interface   Graph.h: one API, one neighbor iterator
        |
   representations   GRAPH_STAR (CSR) | GRAPH_LIST | GRAPH_MATRIX
        |
   input / output    DOT import and export, edge arrays
```

- **Representations** own the memory. Each one fills a small table of
  functions (`GraphOps`), and everything above goes through `Graph.h`.
- **Building blocks** do not depend on the graph and can be used on their
  own. Nearly all are single headers.
- **Algorithms** are plain, single-threaded C functions. They take a
  `const Graph*` (the Kruskal variants also an edge list, which they reorder
  in place), return a result the caller owns, and know nothing about
  threads, devices or servers.
- **The query engine** will wrap the algorithms without rewriting them. Its
  full design is in [ARCHITECTURE.md](ARCHITECTURE.md).

The usual path through the layers: edges come from a DOT file or an array,
`graph_from_edges()` builds the CSR in one shot, and the algorithms read it.
The CSR is never modified afterwards.

### The CSR block

The CSR representation (`GRAPH_STAR`) is the "fast" format and the one the
engine is optimized around:

- **One contiguous block.** The header, offsets, targets and weights for both
  out-arcs and in-arcs live in a single allocation. The arcs of `u` are the
  range `to[heads[u] .. heads[u+1])`, so walking a neighborhood is a plain
  array scan.
- **Position independent.** The header stores byte offsets, not pointers, so
  the block stays valid wherever it is copied: another process, a mapped
  file, a socket, or device memory.
- **Built in O(n + m).** The constructor is a counting sort, with no
  temporary allocations.
- **Immutable.** A block that is never written can be read by any number of
  threads without locks. Run-time updates and GPU execution both build on
  this.

```
one allocation:
[ Star header | heads | to | w | rheads | from | rw ]
    offsets     \__ out-arcs __/  \__ in-arcs ____/
                                   (directed graphs only)
```

Two other representations share the same interface, for the cases where CSR
does not fit:

| Representation | Storage | Neighbor sweep | Memory | Use it for |
|---|---|---|---|---|
| `GRAPH_STAR` | forward/backward star (CSR) | `O(deg)`, contiguous | `O(n+m)` | algorithms and analytics; immutable |
| `GRAPH_LIST` | adjacency lists | `O(deg)` | `O(n+m)` | building or mutating a graph |
| `GRAPH_MATRIX` | flat `n×n` matrix | `O(n)` | `O(n²)` | small dense graphs |

### One algorithm, specialized per representation

Each algorithm is written once, generic over a neighbor iterator, and
instantiated per representation:

```c
/* written once */
static inline __attribute__((always_inline)) void
bfs_visit_with(const Graph* g, int root, Traversal* t, IterOutFn expand, IterNextFn next);

/* CSR instance: the star iterators are inline constants, so the arc loop has no calls */
static void bfs_visit_star_out(const Graph* g, int root, Traversal* t)
{
    bfs_visit_with(g, root, t, star_iter_out, star_iter_next);
}

/* the representation is checked once per visit, never once per arc */
static void bfs_visit(const Graph* g, int root, bool in, Traversal* t)
{
    if (g->repr == GRAPH_STAR) ...                      /* inlined CSR loop */
    else bfs_visit_with(g, root, t, ..., g->ops->iter_next); /* vtable fallback */
}
```

In the CSR instance the compiler sees the iterator bodies (they live in the
private header `src/star.h`) and knows which ones are called. It inlines
them, keeps the cursor in registers and folds away the unused weight branch.
The inner loop of the BFS goes from more than 20 instructions plus a call
per arc to 8 instructions per arc. The list and matrix representations keep
working through the vtable, with the same source code.

### Several algorithms for one problem

No single algorithm is the fastest on every graph, so the engine keeps more
than one and measures them against each other. Spanning forests are the first
example: six functions in `mst.c` that return a forest of the same minimum
weight with different work.

| Function (`Mst.h`) | Algorithm | Input |
|---|---|---|
| `graph_mst_kruskal` | full sort, then one pass | any edge list |
| `graph_mst_quick_kruskal` | incremental quicksort: sorts only as far as the forest reads | any edge list |
| `graph_mst_quick_star_kruskal` | one incremental quicksort per vertex, merged by a heap | edges grouped by source |
| `graph_mst_filter_star_kruskal` | Filter-Kruskal: drops internal edges before sorting them | edges grouped by source |
| `graph_mst_kbest_star_kruskal` | K-best: the K lightest edges of each vertex in a buffer, vertices in a radix heap | edges grouped by source |
| `graph_mst_prim` | Prim, d-ary heap with decrease-key | `GRAPH_STAR` graph |

The two kinds of edge list are distinct types (`EdgeList`, `StarEdgeList`),
so the compiler rejects a list that does not have the grouping an algorithm
relies on.

### Swapping the CSR at run time (planned)

An immutable CSR does not mean a frozen graph. An update will not touch the
block in use: it will build a new one and swap it in.

```
 queries already running  ------->  snapshot A   (freed when the last one ends)

 A + batch of changes  --merge-->   snapshot B
                                        ^
 new queries  --- current pointer ------+        (one atomic swap)
```

1. The batch of insertions and deletions is merged with the current CSR into
   a new block.
2. One atomic pointer swap publishes it: new queries see the new graph.
3. Running queries finish on the old block, which a reference count keeps
   alive until the last of them ends.

Readers take no locks, never see a half-applied update, and the algorithms do
not change. If updates become frequent, a delta overlay on top of the CSR is
the next step. Sections 11 and 13 of [ARCHITECTURE.md](ARCHITECTURE.md) give
the details.

### GPU execution with CUDA (planned)

The CSR block is already in the shape a GPU needs. It is contiguous and holds
offsets instead of pointers, so it can be copied to device memory as it is:
one copy, no conversion, no pointer fix-up. The kernels will read the same
layout as the CPU code.

The goal is a set of GPU-optimized algorithms next to the CPU ones, chosen at
run time when a GPU is present and the graph is large enough to pay for the
transfer, with the CPU path always available. The C library will keep
building without the CUDA toolkit.

The CUDA code is developed on separate branches (`cuda-boruvka`, `prd-mst`:
minimum spanning forests) and will be brought into `main` step by step.

### No hidden costs

- Explicit ownership. Every allocation has one owner, released with
  `*_cleanup()` or the `AUTO_FREE_*` scope guards.
- No global state, so the library is safe to use from several threads on
  different graphs.
- Debug logging (`LOG_DEBUG` / `LOG_ERROR`) compiles to nothing unless it
  is enabled.

## Status

The project is at an early stage and under active development. APIs may
still change.

### Implemented

- **Graphs:** directed and undirected, weighted, in three representations
  behind one API (`Graph.h`), with a uniform neighbor iterator
  (`GraphIter`).
- **Traversals:** BFS and DFS (iterative DFS on an explicit stack), returning
  visit order, tree parents and distances.
- **Connectivity:** connected components for undirected graphs and strongly
  connected components (Kosaraju) for directed ones, returned in a CSR-like
  `Components` block.
- **Minimum spanning forest:** five Kruskal variants (full sort, lazy
  quicksort, lazy quicksort per star, Filter-Kruskal, K-best) and Prim. See
  [docs/MST.md](docs/MST.md) for the notes and measurements behind them; it
  also covers a hybrid variant and the CUDA code, which are not in this
  branch.
- **Building blocks:** d-ary heap, Fibonacci heap, AVL tree, union-find, hash
  map, stack and queue.
- **Edge sorting** (`Sorting.h`), a single header generic over any record
  with a `double w` field, all based on Hoare partition:
  - iterative quicksort on an explicit stack;
  - partial quicksort, which only sorts the first `k` positions;
  - a lazy iterator that returns one edge per step in weight order and only
    does the work needed for the next edge.
- **I/O:** Graphviz DOT import (edge lists with numeric weights) and DOT
  export, including a traversal overlay.
- **Benchmarks:** an MST suite over synthetic and real graphs that checks
  every variant against the full-sort Kruskal, and a bench for graphs of
  10M to 151M edges (`bench/`).
- **Tooling:** instruction-exact profiling with callgrind, and a per-function
  diff between two runs (`tools/`).

### Measured performance

The test graph is the Bay Area road network (`res/BayAreaUs.dot`, 9th DIMACS
Challenge), with 321,270 vertices and 800,172 arcs, stored as `GRAPH_STAR`.
Measured on an Intel i5-7200U under WSL2 with `-O2`; times are medians.

| Operation | Before the inline CSR instances | Now |
|---|---|---|
| BFS, full graph | ~16 ms | **~10 ms** |
| Connected components (undirected) | 17.3 ms | **10.9 ms** |
| Strongly connected components (directed) | 37.8 ms | **29.6 ms** |
| DOT import of the whole graph | | ~0.2 s |

The inline CSR refactor was checked against the previous version: the
order, parents, distances and components it produces are identical (hashed
over the four sample graphs, in both STAR and LIST).

### Known limitations

- `graph_create()` does not build `GRAPH_MATRIX` yet: it always returns an
  error.
- In a directed `GRAPH_LIST`, in-arcs are found by scanning every chain,
  which costs `O(n + m)` per vertex. Kosaraju on a large directed list is
  therefore impractical; convert to `GRAPH_STAR` first.
- DFS gains little from inlining: its iterators must live in the stack
  frames, in memory. A smaller CSR frame of vertex, cursor and end is
  planned.
- `graph_mst_prim()` runs only on a `GRAPH_STAR` graph.
- Every algorithm in this branch is single-threaded and runs on the CPU.
- `graph_convert()` between representations is not implemented yet.

## Roadmap

1. **More algorithms on the CSR.** Dijkstra / A* and bidirectional search,
   shortest paths at scale (contraction hierarchies), PageRank-style
   iterations, and further analytics.
2. **CSR core.** Inline instances for every algorithm, `graph_convert()`, a
   compact DFS frame, and vertex renumbering for graphs whose ids have poor
   locality.
3. **GPU algorithms.** CUDA versions of the parallel-friendly algorithms
   (spanning forests, BFS, SSSP, connected components, PageRank) on the same
   CSR block, with the choice between CPU and GPU made at run time.
4. **CSR swap at run time.** Reference-counted snapshots, batch updates by
   linear merge, atomic publication; later a delta overlay for frequent
   writes.
5. **Query engine.** A server that loads a graph once and answers queries
   concurrently. Each query runs as a stackful coroutine from
   [TurboRoutine](https://github.com/giangian2/TurboRoutine) on a worker
   pool, sliced by cooperative checkpoints, so long traversals never starve
   short queries. See [ARCHITECTURE.md](ARCHITECTURE.md). A working
   prototype exists outside this repository.
6. **Codebase knowledge graphs.** Typed edges and stable vertex names, to
   turn whole repositories into graphs (symbols, calls, definitions,
   dependencies) and expose structural queries to AI agents.
7. **WebAssembly.** A build with a public API, so the engine can run in the
   browser. It is developed on the `wasm-viz` branch.

## Building

```sh
make            # bin/libgraph.a and the bin/main demo (-O0, debuggable)
make OPT=-O2    # optimized build; switching OPT rebuilds from scratch
make DEBUG=1    # LOG_DEBUG / LOG_ERROR on stderr
make run        # runs the demo
make memcheck   # runs the demo under valgrind
make profile    # profiles the demo with callgrind (see below)
make suite      # MST suite, always at -O2 (SUITE="sbm 5": one family, best of 5)
make big        # MST bench on large graphs (BIG="orkut 5": one graph, best of 5)
make clean
```

You need a C11 compiler (`gcc`) and `make`. To render exported DOT files you
also need Graphviz:

```sh
dot -Tsvg out/bayarea.dot -o bayarea.svg
```

The demo (`src/main.c`) builds a random graph and runs a minimum spanning
forest on it.

The suite generates its synthetic graphs. The real and the large ones are
fetched or generated by `tools/fetch_mst_graphs.sh`,
`tools/gen_mst_grid.sh` and `tools/gen_mst_hubs.sh` into `res/mst/`, which
git ignores; missing graphs are skipped.

## Profiling

`make profile` rebuilds at `-O2` and runs the demo under callgrind, which
counts the instructions actually executed and attributes them to source
lines. It does not sample, so two runs of the same binary give exactly the
same numbers. That makes it reliable for asking "did my change reduce the
work?", even on a noisy laptop.

```sh
F=graph_mst_quick_star_kruskal                # the function the demo runs
make profile                                  # whole program
make profile PROFFLAGS="-f $F"            # only inside that function
make profile PROFFLAGS="-f $F -c -B"      # also simulate cache and branch predictor
make profile PROFFLAGS="-f $F -l"         # annotate the sources line by line
make profile PROFFLAGS="-f $F -s before"  # store a baseline
make profile PROFFLAGS="-f $F -d before"  # per-function delta against it
tools/profile.sh --help                          # every option
```

Always profile at `-O2`. At `-O0` the profile is dominated by accessors that
the real build inlines away. Remember that `Ir` counts instructions, not
time: `-c` and `-B` add cache misses and mispredicted branches, which on
large graphs often matter more.

## Project layout

```
include/     public API: Graph.h, Traversal.h, Mst.h, Importer.h, Export.h,
             Generator.h; building blocks: Sorting.h, DHeap.h, FibHeap.h,
             AVL.h, UnionFInd.h, hashmap.h, Stack.h, Queue.h
src/         library sources, private headers and the demo:
               internal.h      shared by every representation (iterator signatures)
               star.h          CSR internals: block accessors, inline iterators
               star_impl.c, list.c, matrix_impl.c   the three representations
               traversal.c     BFS, DFS, components
               mst.c           the spanning forest algorithms
               mst_internal.h  the K-best pieces of mst.c
               main.c          demo, not part of the library
bench/       mst_suite.c, mst_big.c, and record.h (timed runs to CSV)
tools/       profile.sh and cgdiff.c (profiling), full_bench.sh, cachesim.sh,
             graph download and generators
docs/        MST.md, notes and measurements on spanning forests
res/         sample graphs (Bay Area roads, Europe roads, Twitch)
out/         generated output: DOT exports, callgrind profiles (git-ignored)
```

## Contributors

- **Gianluca Bianchi** ([@giangian2](https://github.com/giangian2)), author
  and maintainer.

## License

GNU General Public License v3.0. See [LICENSE](LICENSE).
