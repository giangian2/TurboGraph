# Prior art: connectivity of a weight-threshold (light) subgraph used to filter/compute an MSF, and percolation-based threshold choice

Context (PRD-MST, from the assignment, not a source): each round samples 256 active edge weights. The pivot p is the percentile at which about c*n edges are light (c ~ 1.5). The round computes ONLY the connected components of {w <= p}, deletes heavy edges whose endpoints share a light component (cycle property), keeps light edges active, and finishes with Borůvka after 2-3 rounds.

Notation: [VERIFIED] means read in the primary source; the quote is given. [INFERENCE] is my own deduction. [UNVERIFIED] means not checked in a primary source during this session.

## Q1. Closest practical prior art: sampled-threshold "light first, filter heavy" MST codes (GPU and multicore)

### Takeaway
The closest prior art found is ECL-MST (GPU, SC'23) and the GBBS MSF (multicore, SPAA'18 / TOPC). Each picks a threshold so that a linear number of edges (on the order of n) are light. ECL-MST does this by sampling edge weights; GBBS uses approximate k-th smallest. Each then processes the light edges and deletes every heavy edge whose endpoints already share a component. In both, the light phase computes MSF edges (Kruskal/Borůvka), not bare connectivity, and the light edges are consumed, not kept "active". This is the main technical difference from PRD-MST. ECL-MST's constant (3 x |V| directed CSR edges, about 1.5n undirected edges) appears to coincide numerically with PRD-MST's c ~ 1.5 [INFERENCE, see below].

### Cited Findings
- **ECL-MST** (Fallin, Gonzalez, Seo, Burtscher, SC'23), a CUDA code. [VERIFIED] "we perform only a single filtering step. Specifically, we randomly sample 20 edge weights to estimate the largest weight [τ] of the [k·|V|] lightest edges in the graph. Then, we process the edges with a weight under [τ] in the first phase, filter the remaining edges, and process the edges that were not filtered out, if any, in the second phase. Values between 2 and 4 seem to work well for [k], which are likely to include most of the MST edges in the first phase since an MST has |V|-1 edges." Symbols in brackets were garbled in the PDF text extraction. — [ECL-MST paper, SC'23](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- ECL-MST, evaluation section [VERIFIED]: "we sample 20 random edges to compute the filter threshold. We aim for 3 times the number of edges in the final tree." Fig. 7 caption: "Relative distance from the target filtering threshold of 3 times the number of vertices in the MST." The authors also report that the sampling "rarely chooses an edge weight that yields more than double or less than half as many edges being filtered than we intended." — [ECL-MST paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- ECL-MST source code (ECL-MST_10.cu) [VERIFIED via WebFetch of the source]:
  - `if (avg_deg >= 4) { // use filtered code if average degree is at least 4`
  - `const int num_samples = std::min(g.edges, 20);`
  - `// get threshold for 300% of g.nodes`
  - `const int threshold = sorted_weights[std::min(19, (int)(3.0 * g.nodes * num_samples / g.edges))];`
  - Phase selection: `first ? (wei <= threshold) : (wei > threshold)`. In the second phase a heavy edge is processed only `if (first || (arep != brep))`, where the representatives come from `find`. So heavy edges whose endpoints share a component after the light phase are dropped.
  - Source: [ECL-MST_10.cu](https://userweb.cs.txstate.edu/~mb92/research/ECL-MST/source/ECL-MST_10.cu); repo at [github.com/burtscher/ECL-MST](https://github.com/burtscher/ECL-MST)
- ECL-MST operates on CSR [VERIFIED]: "The code operates on graphs stored in the widely-used CSR format, in which each undirected edge is represented by two directed edges." Its light phase is a full parallel Kruskal/Borůvka hybrid that adds MST edges: "the resulting parallel MST algorithm is nearly identical to the parallelization of Borůvka's algorithm". It credits the filtering idea to Filter-Kruskal [25]: "ECL-MST incorporates this idea." — [ECL-MST paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- **GBBS MSF** (Dhulipala, Blelloch, Shun, "Theoretically Efficient Parallel Graph Algorithms Can Be Fast and Scalable", SPAA'18; arXiv 1805.05208) [VERIFIED]: "Our approach is to perform a constant number of filtering steps. Each filtering step solves an approximate k'th smallest problem in order to extract the lightest 3n/2 edges in the graph (or all remaining edges) and runs Borůvka on this subset of edges. We then filter the remaining graph, packing out any edges that are now in the same component. This idea is similar to the theoretically-efficient algorithm of Cole et al. [34], except that instead of randomly sampling edges, we select a linear number of the lowest weight edges." — [arXiv 1805.05208](https://arxiv.org/abs/1805.05208)
- GBBS [VERIFIED]: "In practice, most of the edges are removed after 3–4 filtering steps, and so the remaining edges can be copied into an edgelist and solved in a single Borůvka step." Also: "it is often the case that the MSF is contained in the first 2n or so lowest weight edges. This motivates running several Borůvka steps on prefixes of the edges sorted by weight, an optimization which is also implemented by other experimental MSF algorithms [96, 116, 130]", where [96] is Filter-Kruskal, [116] is PBBS and [130] is Zhou. — [arXiv 1805.05208](https://arxiv.org/abs/1805.05208)
- GBBS applies the same 3n/2 filtering pattern to maximal matching [VERIFIED]: "Each filter step packs out 3n/2 of the highest priority edges ... In practice, just 3–4 filtering steps are sufficient". — [arXiv 1805.05208](https://arxiv.org/abs/1805.05208)
- The GBBS paper names Cole–Klein–Tarjan (SPAA'96), "Finding minimum spanning forests in logarithmic time and linear work using random sampling", as the theoretical ancestor of the filtering step. [VERIFIED as a citation; CKT content not read.] — [arXiv 1805.05208](https://arxiv.org/abs/1805.05208)

### Inferences
- [INFERENCE] ECL-MST's `g.edges` counts directed CSR arcs, about 2m. The sampled index fraction 3n/g.edges = 3n/(2m), so the light set is about 3n arcs, which is about **1.5n undirected edges**. That is numerically the same light-set size as GBBS (3n/2) and as PRD-MST (c ~ 1.5). The paper's wording "3 times the number of vertices" is in arc units. The Fig. 7 caption ("3 times the number of vertices in the MST") supports this reading, but I did not find an explicit statement in the paper that the 3x is in directed edges.
- [INFERENCE] Neither code justifies its constant by percolation. GBBS gives the empirical claim that the MSF is "contained in the first 2n or so lowest weight edges". ECL-MST justifies k in 2..4 by "an MST has |V|-1 edges". **A percolation-based justification of c ~ 1.5 seems not to be in these sources.**
- [INFERENCE] Differences between PRD-MST and these codes:
  1. ECL and GBBS commit the light MSF (Kruskal/Borůvka adds the tree edges). PRD-MST computes only connected-components labels and leaves light edges active.
  2. ECL does one filtering step and GBBS does a constant number. PRD-MST's 2-3 rounds are similar to GBBS's 3-4.
  3. ECL samples 20 weights, PRD 256.
  4. In GBBS/ECL the "component" used for filtering equals the connectivity of all edges processed so far. Since Borůvka on the light edges produces exactly the light components, **the filter predicate itself (drop heavy e=(u,v) if comp_light(u)==comp_light(v)) is identical**. What differs is only whether the MSF of the light edges is materialized.
- [INFERENCE] Novelty of "connectivity-only" in PRD-MST therefore rests on replacing the MSF of the light part with any CC algorithm, such as Afforest/ECL-CC, which can be cheaper than Borůvka with min-reductions. A later round or the final Borůvka must then still process the light edges. This is a performance/engineering distinction, not a new filtering rule.

### Gaps
- I did not read the Filter-Kruskal paper (Osipov, Sanders, Singler, ALENEX'09) or PBBS MST directly in this session. Both are cited by GBBS/ECL as prior "light-prefix then filter" schemes. Filter-Kruskal uses quicksort-style pivots and filters heavy partitions with the union-find state after recursing on the light part [UNVERIFIED here; likely covered by another researcher].
- I did not find a GPU or parallel MST code that computes only CC (no MSF) of the light subgraph and then leaves light edges active. Absence in my search is not proof of absence.

## Q2. Theory and MapReduce/MPC: filtering and threshold-connectivity reductions

### Takeaway
Lattanzi et al.'s MapReduce "filtering" for MST computes MSFs on random edge partitions, not threshold connectivity. In the same paper, the min-cut algorithm uses exactly the "CC of a threshold subgraph, threshold chosen by a target size, drop edges inside a component" pattern, but on random weights, for contraction. Chazelle–Rubinfeld–Trevisan and Ahn–Guha–McGregor reduce MST weight (not the tree) to counts of connected components of threshold graphs G(≤ w_i). These are the theoretical precedent for "connectivity of threshold subgraphs encodes MST structure".

### Cited Findings
- **Lattanzi, Moseley, Suri, Vassilvitskii, SPAA 2011** [VERIFIED]:
  - General idea: "First, the algorithms use the parallelization of MapReduce to selectively drop, or filter, parts of the input with the goal of reducing the problem size so that the result is small enough to fit into a single machine's memory."
  - MST: "The algorithm works by partitioning the edges of the input graph into subsets of size η and sending each subgraph to its own machine. Then, each machine throws out any edge that is guaranteed not to be a part of any MST because it is the heaviest edge on some cycle in that machine's subgraph." Correctness proof: "any edge that is not part of the MST on a subgraph of G is also not part of the MST of G by the cycle property". Per-part work uses an MST (Chazelle's algorithm) on each partition. So it computes an MSF per random part, with no weight threshold.
  - Source: [Filtering paper PDF](https://www.andrew.cmu.edu/user/moseleyb/papers/spaa29r-lattanzi.pdf)
- Lattanzi et al., min-cut section [VERIFIED]:
  - "The algorithm performs a parallel search on the value t so that contracting all edges with weight at most t results in a graph with n^δ3 vertices."
  - Pseudocode Find_t: "E_j ← {e ∈ E | r_e ≤ τ_j}; cc_j ← number of connected components in G = (V, E_j)". Contract: "CC ← connected components in {e ∈ E | r_e ≤ t} ... Drop self loops (edges in same connected component)".
  - Here the weights r_e are random (Karger contraction), and the threshold is chosen so that the number of light-graph components hits a target. That is connectivity-only of a threshold subgraph, and edges internal to a light component are dropped.
  - Source: [Filtering paper PDF](https://www.andrew.cmu.edu/user/moseleyb/papers/spaa29r-lattanzi.pdf)
- **Chazelle, Rubinfeld, Trevisan, SIAM J. Comput. 34(6), 2005** [VERIFIED]:
  - "We reduce the computation of the MST weight to counting connected components in various subgraphs of G ... let G(ℓ) denote the subgraph of G consisting of all the edges of weight at most ℓ. Define c(ℓ) to be the number of connected components in G(ℓ)".
  - Claim 5: M(G) = n − w + Σ_{i=1}^{w−1} c(i), for integer weights 1..w.
  - The sublinear algorithm estimates each c(i) by sampling vertices and doing bounded BFS. The output is the weight only, not a forest.
  - Source: [CRT paper PDF](https://www.cs.princeton.edu/~chazelle/pubs/mstapprox.pdf)
- **Ahn, Guha, McGregor, "Analyzing Graph Structure via Linear Measurements", SODA 2012** [VERIFIED]:
  - "we reduce the problem of estimating the weight of the minimum spanning tree to the problem of counting the number of connected components in graphs. The reduction uses an idea due to Chazelle et al. [8] ... Let G_i be the subgraph of G consisting of all edges whose weight is at most w_i = (1+ε)^i".
  - The proof uses Kruskal: "Kruskal's algorithm will first add n − cc(G1) edges of weight 1, then cc(G1) − cc(G2) edges of weight (1+ε) etc."
  - Exact MST in the same paper is obtained differently, by emulating Borůvka with adaptive ℓ0-sampling sketches over O(1/ε) rounds: "Our starting point is Boruvka's algorithm for finding the MST".
  - Source: [AGM paper PDF](https://people.cs.umass.edu/~mcgregor/papers/12-dynamic.pdf)

### Inferences
- [INFERENCE] The CRT/AGM identity "number of MST edges with weight > ℓ = c(ℓ) − 1" is the quantitative counterpart of PRD-MST's filter. Knowing only the light-graph components fixes exactly how many heavy edges the MSF still needs (c_light − 1). It also proves that every heavy edge inside a light component is non-MSF. So the conceptual primitive ("only the connectivity of G(≤p) matters for heavy edges") is classical. PRD-MST's contribution would be operational: a sampled percentile pivot, repeated, on a GPU.
- [INFERENCE] Lattanzi's min-cut Find_t/Contract is structurally the closest theory analogue of "CC-only of the light subgraph, threshold tuned to a target, then drop intra-component edges". Its goal (contraction for min-cut) and target (component count n^δ, not light-edge count c·n) differ.

### Gaps
- I did not verify the MPC MST works via connectivity: Andoni–Song–Stein–Wang–Zhong (FOCS'18), Behnezhad et al., and Nowicki's deterministic congested-clique MST (STOC'21). I could not confirm whether any of them uses "CC of G(≤p) with |{w≤p}| = Θ(n)" as a filter.
- I also did not verify Andoni–Nikolov–Onak–Yaroslavtsev (STOC'14, [arXiv 1401.0042](https://arxiv.org/abs/1401.0042)). It does approximate geometric MST in MPC, and I believe (UNVERIFIED) it uses connectivity at geometric distance thresholds; I could not confirm the mechanism.
- Karger–Klein–Tarjan sampling lemma (sample with prob. p, compute the MSF F of the sample, discard F-heavy edges; expected F-light edges ≤ n/p) [UNVERIFIED in this session; standard result]. It requires the MSF of the sample, not just its connectivity, because the F-heavy test needs path maxima.

## Q3. Minimum bottleneck spanning tree (Camerini 1978) and repeated connectivity on weight buckets

### Takeaway
Camerini's 1978 min-max spanning tree algorithm is the classical "connectivity on a median-weight threshold subgraph, then recurse/contract" scheme. It is the clearest precedent for pivot + connectivity-only. I could only verify it through secondary sources.

### Cited Findings
- Camerini, "The min-max spanning tree problem and some extensions", Information Processing Letters 7(1), 1978, DOI 10.1016/0020-0190(78)90030-3 [VERIFIED bibliographic record only] — [MaRDI record](https://portal.mardi4nfdi.de/wiki/Publication:1244239)
- Secondary sources describe a split of the edge set at the median weight with recursion, in O(m) for undirected graphs. Reported complexities conflict between sources (O(m), O(m log n), O(E log E) on Wikipedia). — [Wikipedia: Minimum bottleneck spanning tree](https://en.wikipedia.org/wiki/Minimum_bottleneck_spanning_tree); [STACS 2016 paper](https://drops.dagstuhl.de/storage/00lipics/lipics-vol047-stacs2016/LIPIcs.STACS.2016.27/LIPIcs.STACS.2016.27.pdf)

### Inferences
- [INFERENCE, from the standard description of Camerini] Take the median weight as pivot. If the light half connects the graph, recurse on the light half. Otherwise contract the light components (connectivity only, no MSF) and recurse on the heavy half. This is the "connectivity-only of the light subgraph at a pivot" idea, applied to the bottleneck objective. In the contraction branch, heavy edges inside a light component become self-loops and are discarded, which is the same deletion rule as PRD-MST. Differences: Camerini's pivot is the median (m/2 edges), not c·n, and its goal is MBST, not MSF.

### Gaps
- Camerini's original paper text was not accessed. Pivot rule and contraction details are from memory and secondary sources and should be checked before citing precisely.

## Q4. GPU connected components (Afforest, ECL-CC) used as an MST filter; percolation and giant-component arguments for thresholds

### Takeaway
Afforest explicitly uses a giant-component theorem for random subgraphs (Frieze–Krivelevich–Martin: p ≥ (1+ε)/d gives a Θ(n) component) to argue that an O(|V|)-edge sample captures most connectivity. That is the closest published percolation-style justification of a "linear-in-n sample". I found no paper using Afforest or ECL-CC as the light-subgraph filter of an MST. ECL-MST, from the same group as ECL-CC, uses MST-style processing for its light phase, not CC.

### Cited Findings
- **Afforest** (Sutton, Ben-Nun, Barak, IPDPS 2018), uniform edge sampling [VERIFIED]: "We now show how for certain families of input graphs, a random subgraph with O(|V|) edges can be sampled, such that connectivity is partially preserved. Let G be a connected (single-component) d-regular graph ... Let G_p be a random subgraph obtained from G by independently sampling edges with a probability of p. Frieze et al. [11] proved that under mild conditions for G, if p ≥ (1+ε)/d for some ε > 0, then G_p contains a connected component of size Θ(n) almost surely". Here [11] is Frieze, Krivelevich, Martin, "The emergence of a giant component in random subgraphs of pseudo-random graphs", RSA 24(1), 2004. — [Afforest PDF](https://www.mosix.cs.huji.ac.il//pub/Parallel_Graph_Connectivity.pdf)
- Afforest neighbor sampling [VERIFIED]: "a fixed number of random edges are selected for each vertex. This way, the O(|V|) random edges are equally distributed across vertices and components of the graph."
- Afforest large-component skipping [VERIFIED]: "a natural choice for an intermediate component to skip is the largest identified component. Typical large-scale real-world graphs [12], [13], [14] comprise one large component (c_max), covering >90% of the vertices". [14] is Janson–Knuth–Łuczak–Pittel, "The birth of the giant component".
- Afforest also frames CC through spanning forests: "for finding the CCs of the graph, it is sufficient to only process a SF of the graph". It does not discuss weighted MST.
- Source for all Afforest items: [Afforest PDF](https://www.mosix.cs.huji.ac.il//pub/Parallel_Graph_Connectivity.pdf)
- Random-MST literature [VERIFIED snippet only]: "Theory of minimum spanning trees II" studies the minimum spanning forest of bond-diluted graphs and notes properties "expected to be similar for all p above the threshold for bond percolation, p_c". This is statistical physics, not an algorithm. — [arXiv 0909.5343](https://arxiv.org/pdf/0909.5343)

### Inferences
- [INFERENCE] For an Erdős–Rényi-like light subgraph with c·n edges, the average degree is 2c. With c = 1.5 that is 3, well above the giant-component threshold (average degree 1, i.e. c = 0.5). So "c ≈ 1.5 motivated by percolation" puts the light subgraph clearly in the supercritical regime, where a giant light component absorbs most vertices. Most heavy edges then have both endpoints in it and are deleted.
- [INFERENCE] Afforest's argument is about connectivity of a random edge sample. In PRD-MST the light subgraph is the lightest edges, which is uniform random only if weights are i.i.d. and independent of structure. For random weights this matches the Kruskal-process / Erdős–Rényi coupling used in random-MST theory (e.g., the successive-MST literature, [arXiv 1906.01533](https://ar5iv.arxiv.org/html/1906.01533), which treats Kruskal on i.i.d. weights as a random-graph process). This coupling breaks for adversarial or correlated weights, such as road networks.
- [INFERENCE] I found no work that uses percolation or giant-component reasoning to pick the light-set size for MST filtering. ECL-MST (k in 2..4, "MST has |V|-1 edges") and GBBS ("MSF is contained in the first 2n or so lowest weight edges") justify their constants empirically or by tree size. Combining (a) a sampled percentile pivot at c·n, (b) CC-only of the light set with a fast CC kernel (Afforest/ECL-CC style), (c) keeping light edges active, and (d) a percolation rationale appears to be new as a combination. Each ingredient individually has close precedent: (a) ECL-MST/GBBS, (b) Camerini and Lattanzi min-cut Contract, (d) Afforest.

### Gaps
- I did not check ECL-CC (Jaiganesh & Burtscher, HPDC'18) or the GPU MSF codes by Vasconcellos et al. and Sousa et al. for any CC-as-filter step.
- I did not check cuGraph or Gunrock MST implementations.
- No source was found linking Karger-style sampling to percolation thresholds for MST. Karger's (and KKT's) sampling argument is a counting/union bound, not percolation [UNVERIFIED in this session].

## Addendum (2026-12-04): MPC and Congested Clique works checked on the full text

- **Hegeman, Pandurangan, Pemmaraju, Sardeshmukh, Scquizzato (PODC 2015)**, as described in Nowicki (STOC 2021, arXiv 1912.04239, Lemma 5.1).
  Reduction of MST to connected components of prefixes by weight [VERIFIED in Nowicki's text]. The text says that an edge is in the MST "iff its endpoints belong to different connected components of the graph containing only the edges of G that are lighter than e". The edges are sorted and split into blocks E_1, E_2, ... of n edges each. For each i, the algorithm computes the connected components of E_1 ∪ ... ∪ E_{i-1}, then simulates Kruskal on E_i. To keep the total size small, a KKT sparsification first reduces the graph to O(√(mn)) edges.
  **This is the closest precedent to PRD-CC**: connectivity alone of the lighter subgraph decides the heavier edges.
- **Nowicki (STOC 2021)** makes the sparsification deterministic: MSFs of the edges between vertex blocks (Korhonen's Sparsify), justified by the cycle property. The rest is the Hegeman et al. reduction.
- **Andoni, Song, Stein, Wang, Zhong (FOCS 2018, arXiv 1805.03055)**, Section 1.3 and Appendix G, Lemma G.2.
  To decide the edges e_i..e_j, the algorithm contracts the first i-1 edges using only the connectivity algorithm, then solves the MSF of the group in the contracted graph. Groups by weight are handled in parallel and recursively [VERIFIED].
- **Zhou (KIT 2017)** is a shared-memory CPU thesis: Borůvka on an edge list, the basis of GBBS. It is not on GPU.

Consequence for PRD-MST. "Connectivity of the subgraph below a threshold, used to decide or discard the heavier edges" is a known tool in MPC and Congested Clique theory, and it must be cited (Hegeman et al. 2015, Andoni et al. 2018, Nowicki 2021, Chazelle et al. 2005 for estimating the MST weight).
None of these works:
- is a practical GPU implementation;
- keeps the light edges active through repeated rounds of pruning;
- picks the threshold adaptively at about c·n light edges (percolation);
- finishes with a single Borůvka.

The contribution of PRD-CC therefore has to be stated as a practical, engineered adaptation of this reduction to GPUs, not as a new principle.
