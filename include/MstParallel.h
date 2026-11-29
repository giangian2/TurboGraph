#ifndef MST_PARALLEL_H
#define MST_PARALLEL_H

#include "../include/Graph.h"

/* ---- parallel MST (pthreads) ------------------------------------------- */

/*
 * The hybrid of graph_mst_filter_kbest_kruskal (Mst.h) seeded by Borůvka
 * rounds, its passes over the list split among `threads` pthreads (a
 * default when <= 0). Same contract as the sequential variants.
 */
GraphEdge* graph_mst_filter_kbest_kruskal_parallel(const Graph* g, StarEdgeList edges, int* mst_size,
                                              int threads);

/*
 * Borůvka on the list, its passes split among `threads` pthreads (a default
 * when <= 0): the parallel baseline of the hybrid above. The list is
 * compacted in place.
 */
GraphEdge* graph_mst_boruvka_parallel(const Graph* g, StarEdgeList edges, int* mst_size, int threads);

#endif /* MST_PARALLEL_H */
