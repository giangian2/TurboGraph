# Prior art: threshold- and pivot-based edge filtering in sequential and shared-memory parallel MSF algorithms (for judging PRD-MST's novelty)

What PRD-MST does differently, used as the yardstick throughout:
- (A) For the light part it computes only connected components (CC), with no MSF.
- (B) The pivot is a percentile from a 256-edge sample, aimed at about c·n light edges with c≈1.5.
- (C) The light edges stay active and are not resolved or removed.
- (D) It runs a few rounds, then hands off to Borůvka.

Method: I read primary sources directly. For GBBS I used the arXiv/TOPC PDF (text extracted locally) and the GitHub source. For PBBS I used the PPoPP'12 paper PDF and the GitHub source. For Filter-Kruskal I used Osipov's KIT PhD thesis, which reproduces the ALENEX'09 pseudocode. For Filter-Borůvka I used the arXiv PDF of Sanders & Schimek. KKT and Camerini come only from Wikipedia, a secondary source. GitHub source code was read through a summarizing fetch tool, so treat those code quotes as near-verbatim, not checked line by line.

## Q1. GBBS MSF: does it take about 3n/2 lightest edges, run Borůvka on them, and filter the rest?

### Takeaway
Yes, confirmed in both the paper and the code. Each filtering step extracts about the 3n/2 lightest remaining edges. The split weight is an approximate k-th smallest, estimated from a random sample of 2000 edges. GBBS runs a full Borůvka MSF on that light prefix and adds the edges to the MSF. The light edges are removed from the graph. Remaining edges whose endpoints share a component are then packed out. GBBS resolves the light part (a full MSF) and does not keep it. That differs from PRD-MST on points (A) and (C). The constant 3n/2 is essentially the same as PRD-MST's c≈1.5, but GBBS gives it no percolation justification.

### Cited Findings
- Paper text (TOPC version, arXiv 1805.05208, "Minimum Spanning Forest" section): "Our approach is to perform a constant number of filtering steps. Each filtering step solves an approximate k'th smallest problem in order to extract the lightest 3n/2 edges in the graph (or all remaining edges) and runs Borůvka on this subset of edges. We then filter the remaining graph, packing out any edges that are now in the same component. This idea is similar to the theoretically-efficient algorithm of Cole et al. [34], except that instead of randomly sampling edges, we select a linear number of the lowest weight edges." — [Dhulipala, Blelloch, Shun, arXiv 1805.05208](https://arxiv.org/abs/1805.05208)
- The same paper: "In practice, most of the edges are removed after 3–4 filtering steps, and so the remaining edges can be copied into an edgelist and solved in a single Borůvka step." — [arXiv 1805.05208](https://arxiv.org/abs/1805.05208)
- The same paper places the idea in prior work: "in practice, it is often the case that the MSF is contained in the first 2n or so lowest weight edges. This motivates running several Borůvka steps on prefixes of the edges sorted by weight, an optimization which is also implemented by other experimental MSF algorithms [96, 116, 130]." Here [96] = Osipov, Sanders, Singler, Filter-Kruskal (ALENEX 2009); [116] = Shun et al., PBBS (SPAA 2012); [130] = W. Zhou, "A practical scalable shared-memory parallel algorithm for computing minimum spanning trees", Master's thesis, KIT, 2017. [34] = Cole, Klein, Tarjan, SPAA 1996. — [arXiv 1805.05208](https://arxiv.org/abs/1805.05208)
- The same paper: "Each run computes a new set of edges that are now in the MSF which can be used to filter the remaining edges that are now shortcut by the newly added edges." Filtering is driven by the MSF edges Borůvka finds. — [arXiv 1805.05208](https://arxiv.org/abs/1805.05208)
- The same paper's bounds: Borůvka MSF in "O(m log n) work and O(log² n) depth on the PW-TRAM", and "Each filtering step costs O(m) work and O(log m) depth". — [arXiv 1805.05208](https://arxiv.org/abs/1805.05208)
- Source code `benchmarks/MinimumSpanningForest/Boruvka/MinimumSpanningForest.h`:
  - Batch size: `size_t split_idx = std::min((3 * n) / 2, (size_t)GA.m);`.
  - Large-memory variant: `(round == 0) ? std::min((9 * n) / 8, (size_t)GA.m) : std::min(n / 2, (size_t)GA.m)`.
  - Number of filter steps: `constexpr size_t n_filter_steps = 5;`.
  - Main loop: `while (GA.m > 0) { auto E = (round < n_filter_steps) ? get_top_k(GA, split_idx, r, round == 0) : get_all_edges(GA); ... }`.
  - Pivot selection by sampling: `constexpr size_t sample_size = 2000;`, `parlay::sample_sort_inplace(...)`, `size_t ind = ((double)(k * sample_edges.size())) / G.m; auto splitter = sample_edges[ind];`.
  - Heavy ties at the split weight (when they are ≥20% of the sample) are broken by hashing.
  
  — [GBBS source, GitHub](https://github.com/ParAlg/gbbs/blob/master/benchmarks/MinimumSpanningForest/Boruvka/MinimumSpanningForest.h)
- Code, light edges are extracted and removed: the predicate inside `get_top_k` is `if (wgh <= split_weight) return 2; // return in array`, applied through `filter_edges(G, ...)`. The extracted edges are passed to `Boruvka(E, ..., mst)`. — [GBBS source](https://github.com/ParAlg/gbbs/blob/master/benchmarks/MinimumSpanningForest/Boruvka/MinimumSpanningForest.h)
- Code, the heavy-edge filter checks components only: `auto c_src = parents[src]; auto c_ngh = parents[ngh]; return c_src == c_ngh;` followed by `filter_edges(GA, filter_pred);` with the comment "pack out all edges in the graph that are shortcut by the added edges". — [GBBS source](https://github.com/ParAlg/gbbs/blob/master/benchmarks/MinimumSpanningForest/Boruvka/MinimumSpanningForest.h)

### Inferences
- GBBS against the four axes:
  - (a) Full Borůvka MSF of the light prefix.
  - (b) Pivot from 2000 random samples, targeting k = 3n/2 light edges (9n/8, then n/2, in largemem mode).
  - (c) Light edges are resolved and removed from GA.
  - (d) Parallel, on shared memory.
- Two parts of PRD-MST are closely anticipated by GBBS. One is the sample-based pivot targeting a light set of about 1.5n edges. The other is the "same component → delete" filter of the heavy edges, run for a few rounds before a final Borůvka. The 3n/2 constant matches PRD-MST's c≈1.5 almost exactly.
- What GBBS lacks:
  - It does not skip the light MSF; it computes one.
  - It does not keep light edges active.
  - It gives no percolation motivation for the constant. The only justification is the empirical remark about "first 2n or so lowest weight edges".
- GBBS's filter uses `parents[]`, the components of the *MSF found so far*. Those equal the components of the subgraph of light edges processed so far. A heavy-edge filter computed from CC alone therefore deletes exactly the same heavy edges as GBBS's round. The difference lies in the light-side work (CC vs MSF) and in what happens to the light edges afterwards.

### Gaps
- I did not read the SPAA 2018 conference version separately. The quotes come from the extended arXiv/TOPC version (dated August 2019 in the PDF).
- I did not read Zhou's 2017 KIT Master's thesis [130], on which GBBS's Borůvka is based. It may contain the original prefix/filter design and constants.

## Q2. PBBS MST: filtering in parallel Kruskal with deterministic reservations

### Takeaway
PBBS's parallel Kruskal (Blelloch, Fineman, Gibbons, Shun, PPoPP 2012) sorts only the smallest k = min(|E|, 4|V|/3) edges and runs the MSF (Kruskal with deterministic reservations) on them. It then filters the remaining edges by union-find component. The light part is again fully resolved by an MSF. In the current GitHub code, a `k = min(5n/4, m)` variable is reported to exist but apparently goes unused, with all edges sorted.

### Cited Findings
- Paper: "In our code we also make a further optimization: We sort only the smallest k edges (k = min(|E|, 4|V|/3) in our experiments) and run MSF on those, so that the remaining edges can be filtered out avoiding the need to sort them all. The sequential algorithm to which we compare our code does the same optimization." — [Blelloch, Fineman, Gibbons, Shun, "Internally Deterministic Parallel Algorithms Can Be Fast", PPoPP 2012](https://jshun.csail.mit.edu/determ.pdf)
- Paper: "We use a parallel variant of Kruskal's algorithm... We can therefore use deterministic reservations prioritized by the sorted order to insert the edges... we need to reserve both endpoints of an edge". — [determ.pdf](https://jshun.csail.mit.edu/determ.pdf)
- Current code, `benchmarks/minSpanningForest/parallelKruskal/MST.C`, as reported by the summarizing fetch tool:
  - `size_t k = min<size_t>(5 * n / 4, m);` is declared but reportedly unused.
  - The code does `parlay::sort(IW, edgeLess)` over all edges.
  - It runs `pbbs::speculative_for<vertexId>(UFStep1, 0, IW1.size(), 20, false);`.
  
  — [pbbsbench, GitHub](https://github.com/cmuparlay/pbbsbench/blob/master/benchmarks/minSpanningForest/parallelKruskal/MST.C)

### Inferences
- PBBS (2012 paper version) against the four axes:
  - (a) Full MSF (parallel Kruskal) of the light prefix.
  - (b) A fixed multiple of n (4n/3), taken as a k-smallest selection, not a sampled percentile.
  - (c) Light edges are resolved.
  - (d) Parallel, on shared memory.
- A threshold at about 1.33n lightest edges was therefore already used in 2012, close to PRD-MST's 1.5n.

### Gaps
- I did not read the current PBBS code myself line by line. The "k unused" claim comes from a tool summary. Older PBBS releases (2012) presumably implemented the filtering described in the paper, but I did not check which commit removed it.

## Q3. Filter-Kruskal (Osipov, Sanders, Singler, ALENEX 2009) and parallel descendants (Filter-Borůvka, Sanders & Schimek IPDPS 2023)

### Takeaway
Filter-Kruskal works like quicksort:
- It picks a pivot edge and partitions the edges into light and heavy.
- It recurses on the light part, which computes the MSF of the light edges.
- Before recursing on the heavy part, it filters out the heavy edges whose endpoints are in the same union-find component.

Filter-Borůvka (Sanders & Schimek) keeps this structure and swaps the Kruskal base case for Borůvka. Its pivot is the median of a random sample of edges. In both, the light part is fully resolved (MSF) and the filter is a component test. Neither keeps light edges active or skips the light MSF.

### Cited Findings
- Filter-Kruskal pseudocode (Algorithm 7 in Osipov's thesis, reproducing the ALENEX'09 paper):
  ```
  Filter-Kruskal(E, T, P):
    if m ≤ kruskalThreshold(n,|E|,|T|) then Kruskal(E,T,P)
    else pick a pivot p ∈ E
         E≤ := ⟨e ∈ E : e ≤ p⟩ ; E> := ⟨e ∈ E : e > p⟩
         Filter-Kruskal(E≤,T,P)
         E> := Filter(E>,P)
         Filter-Kruskal(E>,T,P)
  Filter(E,P): return ⟨{u,v} ∈ E : u,v are in different components of P⟩
  ```
  — [V. Osipov, PhD thesis, KIT 2014, ch. 8](https://publikationen.bibliothek.kit.edu/1000042377/3208862)
- The thesis also notes: "any choice of the function kruskalThreshold works as long as kruskalThreshold(n,|E|,|T|) = O(n)". The pivot is simply "pick a pivot p ∈ E", which is random/quicksort-style. — [Osipov thesis](https://publikationen.bibliothek.kit.edu/1000042377/3208862)
- Expected running time for random edge weights: O(m + n log n log(m/n)). — [Osipov thesis](https://publikationen.bibliothek.kit.edu/1000042377/3208862)
- Parallelization (§8.3.3): "we can parallelize partitioning, sorting, and filtering. ... the find-operations done for filtering are logically completely independent although, due to path compression, there may be simultaneous read and write accesses ... Only the union-find operations in the Kruskal-call for the base case have to be executed sequentially." A multicore version was implemented. — [Osipov thesis](https://publikationen.bibliothek.kit.edu/1000042377/3208862)
- Prior art cited there:
  - qKruskal (Brennan): "partition the edges into a light part and a heavy part. Recurse on the light part. If the MST is not complete yet, recurse on the heavy part."
  - Filtering in heap-based Kruskal [85].
  
  — [Osipov thesis](https://publikationen.bibliothek.kit.edu/1000042377/3208862)
- Filter-Kruskal+ (§8.3.4) also identifies some MST edges early: those outside the 2-core of the contracted multigraph of surviving edges. — [Osipov thesis](https://publikationen.bibliothek.kit.edu/1000042377/3208862)
- Sanders & Schimek: "Filter-Kruskal partitions the edges into light edges E≤ and heavy edges E> similar to quicksort. It first recurses on the light edges computing an MSF T of (V, E≤). Before also recursing on E>, it filters them by eliminating those inside a connected component of T. ... Filter-Kruskal has an Ω(n) critical path length since MST edges are found sequentially. To eliminate this bottleneck, we propose Filter-Borůvka which replaces Kruskal's algorithm by Borůvka's algorithm in the base case. To facilitate subsequent filtering, we modify the output specification of the underlying Borůvka algorithm to also provide component representatives within the MSF for each vertex." — [Sanders & Schimek, "Engineering Massively Parallel MST Algorithms", IPDPS 2023, arXiv 2302.12199](https://arxiv.org/abs/2302.12199)
- Filter-Borůvka pivot: "For PIVOTSELECTION, randomly sampled edges are sorted with a distributed sorting algorithm... Afterwards, the median of the sample is broadcasted as pivot element w_pivot." The recursion stops when "ISSPARSE", meaning the number of edges is in O(n). Their analysis assumes stopping at ≤ cn edges with c > 3. — [arXiv 2302.12199](https://arxiv.org/abs/2302.12199)
- Filter-Borůvka filtering: "For edges (u, v) that are within one component of the previously computed partial MSF T, we now find u = v. Thus, these can be discarded easily." — [arXiv 2302.12199](https://arxiv.org/abs/2302.12199)
- Sanders & Schimek also note that "The shared-memory Borůvka-variant described in [15] has some similarities to our distributed Filter-Borůvka ... but uses iterative skewed partitioning rather than [recursive median splitting]". From context, [15] appears to be the fast shared-memory MST they borrow Min-Priority-Write from, likely Zhou/GBBS. — [arXiv 2302.12199](https://arxiv.org/abs/2302.12199)

### Inferences
- Filter-Kruskal against the four axes:
  - (a) Full MSF of the light part (recursive Kruskal).
  - (b) A random pivot edge giving a quicksort-style split around the median (not tied to n). The base-case threshold is O(n).
  - (c) Light edges are resolved.
  - (d) Sequential, with a multicore version in which partition, sort and filter are parallel but the base-case union-find is sequential.
- Filter-Borůvka against the four axes:
  - (a) Full Borůvka MSF of the light part.
  - (b) Median of a random sample, recursing until O(n) edges remain.
  - (c) Light edges are resolved.
  - (d) Distributed-memory and multithreaded.
- In all of these, the filter is a "same component" test, as in PRD-MST. The components come from the MSF of the light part, and for any subgraph those equal the CC of the light part. The sampled pivot is also prior art (Filter-Borůvka, GBBS).

### Gaps
- I did not obtain the ALENEX'09 PDF itself, only the thesis chapter that reproduces it. I could not verify any specific pivot-selection details in the ALENEX implementation (for example, sample median versus a random edge).
- I found no GPU Filter-Kruskal paper within this sub-scope (CPU/PRAM only).

## Q4. Karger-Klein-Tarjan: sampling plus F-heavy filtering

### Takeaway
KKT samples each edge with probability 1/2 and recursively computes the MSF F of the sample. It then deletes the F-heavy edges: those heavier than the maximum edge on the F-path between their endpoints. This needs an MSF plus a linear-time MST verification (path-maximum) structure. It is strictly stronger than, and different from, a connectivity-only filter.

### Cited Findings
- Steps: "Run two successive Borůvka steps on G"; form H by "selecting each edge in G' with probability 1/2," recursively compute H's MSF F; "Remove all F-heavy edges from G' using a linear-time MST verification algorithm"; recurse on the rest. F-heavy means "weight is strictly greater than the weight of the heaviest edge on the path from u to v in F". — [Wikipedia, Expected linear time MST algorithm](https://en.wikipedia.org/wiki/Expected_linear_time_MST_algorithm)
- The Filter-Kruskal authors contrast their approach with KKT: KKT "can filter out edges without any sorting using sophisticated data structures that can check whether an edge e is the heaviest edge on the cycle defined by the minimum spanning forest (MSF) of an edge sample and e". Filter-Kruskal instead recurses on the lighter half with "a simple union-find data structure". — [Osipov thesis](https://publikationen.bibliothek.kit.edu/1000042377/3208862)
- GBBS calls its approach "similar to the theoretically-efficient algorithm of Cole et al. [34] (SPAA 1996, parallel KKT), except that instead of randomly sampling edges, we select a linear number of the lowest weight edges." — [arXiv 1805.05208](https://arxiv.org/abs/1805.05208)

### Inferences
- KKT against the four axes:
  - (a) Full MSF of a random (not threshold) sample, plus path-max verification.
  - (b) No weight threshold; the sample is a random half of the edges.
  - (c) Sample edges are not discarded; they all go back into the recursion. Only F-heavy edges are removed.
  - (d) Sequential (KKT), with a parallel PRAM version by Cole-Klein-Tarjan.
- A threshold sample (w ≤ p) is a special case. If F is the MSF of all edges with w ≤ p, then a heavy edge (w > p) is F-heavy exactly when its endpoints are connected in F, which is the same as being connected by light edges. For a threshold sample, the KKT test therefore collapses to a CC test, with no path-max verification needed. This is the logical basis of PRD-MST's filter. My deduction: PRD-MST is a "threshold-sample KKT filter evaluated with connectivity only", with the sample kept, as in KKT.

### Gaps
- I did not read the original KKT JACM 1995 paper or Cole-Klein-Tarjan SPAA 1996 directly. KKT details come from Wikipedia, a secondary source.

## Q5. Works that filter heavy edges using only the connected components (no MSF) of a threshold subgraph

### Takeaway
The closest classical precedent is Camerini's 1978 minimum-bottleneck spanning tree algorithm. It splits the edges at the median weight, tests whether the light half connects the graph (connectivity only), and otherwise contracts the light components and recurses on the heavy half. Its goal is a bottleneck tree, not an MST, and it contracts and recurses rather than keeping light edges and iterating. I found no CPU/PRAM MSF algorithm that does all three of the following:
- (i) computes only CC of a threshold subgraph,
- (ii) uses it to delete heavy intra-component edges,
- (iii) keeps the light edges unresolved for later rounds.

This is a negative result from a limited search, not proof of absence.

### Cited Findings
- Camerini: "It half divides edges into two sets. The weights of edges in one set are no more than that in the other. If a spanning tree exists in subgraph composed solely with edges in smaller edges set..., If a spanning tree does not exist, it combines each disconnected component into a new super vertex... Repeat this process until two (super) vertices are left". The cited original is P. M. Camerini, "The min-max spanning tree problem and some extensions", Inf. Proc. Letters 7(1):10–14, 1978. — [Wikipedia, Minimum bottleneck spanning tree](https://en.wikipedia.org/wiki/Minimum_bottleneck_spanning_tree)
- In massively parallel (MPC) theory, MST/clustering is framed around threshold graphs, whose clusters are the CC of the edges ≤ t. Computing them exactly in o(log n) rounds is considered hard under the 1-vs-2-cycle conjecture. — [arXiv 2408.06455, "Massively Parallel Minimum Spanning Tree in General Metric Spaces"](https://arxiv.org/abs/2408.06455) (seen only via a search-result summary)

### Inferences
- Camerini against the four axes:
  - (a) Connectivity only for the "is the light half spanning?" decision, though the Wikipedia description says a spanning forest of each component is kept for the output.
  - (b) Median of the edge weights.
  - (c) Light components are contracted, not kept as active edges.
  - (d) Sequential.
- A standard fact (the cycle property, also stated in Osipov's thesis for Kruskal's skip rule) is that an edge {u,v} with w > p that lies inside one component of G[w ≤ p] closes a cycle in which it is the heaviest edge. It can therefore be removed. The CC-only filter is thus "textbook-correct". Its novelty can only rest on the algorithm design (deferring or skipping the light MSF and re-using light edges across rounds), not on the filter rule.
- The literal filtering rule of PRD-MST is identical in effect to GBBS's (same 1.5n constant, sampled pivot, a few rounds, then Borůvka), because GBBS's MSF components equal the light-edge CC. The differences that might be novel:
  - PRD-MST replaces the light MSF with CC (cheaper on GPU: hooking plus compression, no min-edge selection or MST-edge bookkeeping).
  - PRD-MST keeps the light edges active, so its later Borůvka must re-process them, while GBBS commits them.
  - The percolation-based motivation for c≈1.5, and the GPU setting.
  
  Whether CC-then-final-Borůvka is a net win over GBBS's resolve-as-you-go is an empirical question.
- Not searched in depth, or not found: Chazelle's and Pettie-Ramachandran's algorithms rely on soft heaps and decision trees. As far as I know they do not use CC-only threshold filtering, but I did not verify this in sources for these notes.

### Gaps
- I could not find a published shared-memory or PRAM MSF algorithm that explicitly computes only connectivity (no MSF) of a weight-threshold subgraph and keeps the light edges. The search was limited (about 15 tool calls), so this is not proof of absence. Recommended follow-ups:
  - Zhou's 2017 KIT thesis.
  - Bader & Cong's MST papers (2004–2006).
  - GPU MST papers (Vineet et al., ECL-MST, Jucele/Gunrock), outside this sub-scope.
  - "MST via log-many connectivity calls" reductions in PRAM and MPC theory, for example the binary-search-on-weights reduction of MSF to connectivity.
- I did not verify Chazelle (JACM 2000) or Pettie-Ramachandran (JACM 2002) against primary sources.
- Camerini was verified only through Wikipedia, not the original 1978 paper.
