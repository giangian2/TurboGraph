#ifndef MST_PARALLEL_H
#define MST_PARALLEL_H

#include "../include/Graph.h"

/* ---- parallel MST (pthreads) ------------------------------------------- */

/*
 * Borůvka on the list, its passes split among `threads` pthreads (a default
 * when <= 0); with threads = 1 it is the sequential Borůvka the benches
 * compare. Same contract as the sequential variants (Mst.h). The list is
 * compacted in place.
 */
GraphEdge* graph_mst_boruvka_parallel(const Graph* g, StarEdgeList edges, int* mst_size, int threads);

#endif /* MST_PARALLEL_H */
