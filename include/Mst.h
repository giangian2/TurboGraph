#ifndef MST_H
#define MST_H

#include "../include/Graph.h"

/*
 * Minimum spanning forest of an undirected graph g by Kruskal. The edge list
 * holds the edges of g, each once (see EdgeList / StarEdgeList in Graph.h),
 * and is reordered in place. Returns a malloc'd array of the forest edges
 * (to free()), *mst_size receives its length: n - 1 if g is connected,
 * n - #components otherwise. NULL on error or directed g.
 *
 * The variants differ in how much they sort. Those that exploit the edges
 * being grouped by source take a StarEdgeList, the others any EdgeList.
 */
GraphEdge* graph_mst_kruskal(const Graph* g, EdgeList edges, int* mst_size);
GraphEdge* graph_mst_quick_kruskal(const Graph* g, EdgeList edges, int* mst_size);

GraphEdge* graph_mst_quick_star_kruskal(const Graph* g, StarEdgeList edges, int* mst_size);
GraphEdge* graph_mst_kbest_star_kruskal(const Graph* g, StarEdgeList edges, int* mst_size);
GraphEdge* graph_mst_filter_star_kruskal(const Graph* g, StarEdgeList edges, int* mst_size);
GraphEdge* graph_mst_filter_kbest_kruskal(const Graph* g, StarEdgeList edges, int* mst_size);

/*
 * Minimum spanning forest by Prim with a d-ary heap and decrease-key, on the
 * adjacency of g (no edge list): fastest on a GRAPH_STAR graph. Same result
 * contract as the Kruskal variants above.
 */
GraphEdge* graph_mst_prim(const Graph* g, int* mst_size);

#endif /* MST_H */
