CC      = gcc
NVCC	= nvcc
# Optimization level, overridable from the command line:
#   make            ordinary build, -O0, easy to step through
#   make OPT=-O2    optimized build, required for profiling and measuring
# Changing OPT invalidates the objects already compiled (see $(OPTSTAMP)
# below), so build/ can never end up holding a mix of the two.
OPT     ?= -O0
CUDA	?= 0
# Structured debug logging (see include/Debug.h), off by default:
#   make            LOG_DEBUG/LOG_ERROR compile to nothing
#   make DEBUG=1    -DDEBUG, every LOG_DEBUG/LOG_ERROR prints to stderr
DEBUG   ?= 0
CFLAGS  = -std=c11 -Wall -Wextra -g -Iinclude $(OPT)
ifeq ($(DEBUG),1)
CFLAGS += -DDEBUG
endif

# library sources (main.c is NOT part of the library)
# DHeap.h, FibHeap.h, AVL.h, UnionFInd.h, Sorting.h and hashmap.h are single headers: nothing to compile
SRC 		= src/graph.c src/list.c src/star_impl.c src/matrix_impl.c src/queue.c src/stack.c \
      		src/importer.c src/traversal.c src/mst.c src/export.c
HDR 		= $(wildcard include/*.h) $(wildcard src/*.h)
OBJ 		= $(SRC:src/%.c=build/%.o)
LIB 		= bin/libgraph.a

LDLIBS = -lm

CUDA      ?= 0
GPU_ARCH  ?= native
CUDA_HOME ?= /usr/local/cuda
NVCC      ?= $(CUDA_HOME)/bin/nvcc
CUDA_LIBS ?= -L$(CUDA_HOME)/lib64 -lcudart_static -lstdc++ -lpthread -ldl -lrt
NVFLAGS    = -std=c++17 -O3 -arch=$(GPU_ARCH) -Iinclude -Icuda/include
CUDATAG    = off
ifeq ($(CUDA),1)
CFLAGS  += -DGRAPH_CUDA -Icuda/include
OBJ     += $(patsubst cuda/%.cu,build/%.cu.o,$(wildcard cuda/*.cu))
HDR     += $(wildcard cuda/include/*.h)
LDLIBS  += $(CUDA_LIBS)
CUDATAG  = $(GPU_ARCH)
endif

# Witness of the optimization level (and DEBUG setting) build/ was produced
# with: the file name embeds both, so switching either means it does not
# exist, the rule fires and throws the stale objects away before recompiling.
OPTSTAMP = build/.opt$(subst -,,$(OPT))-debug$(DEBUG)-cuda-$(CUDATAG)

all: $(LIB) bin/main

# your program, linked against the library
bin/main: src/main.c $(LIB) | bin
	$(CC) $(CFLAGS) $< -Lbin -lgraph -lm -o $@

$(LIB): $(OBJ) | bin
	ar rcs $@ $^

build/%.o: src/%.c $(HDR) $(OPTSTAMP) | build
	$(CC) $(CFLAGS) -c $< -o $@

build/%.cu.o: cuda/%.cu $(HDR) $(OPTSTAMP) | build
	$(NVCC) $(NVFLAGS) -c $< -o $@

bin/cuda_test: cuda/test.c $(LIB) | bin
	$(CC) $(CFLAGS) $< -Lbin -lgraph $(LDLIBS) -o $@

$(OPTSTAMP): | build
	rm -f build/*.o build/.opt* $(LIB)
	touch $@

# main.c reads res/ and writes out/, both relative to the project root
run: bin/main | out
	./bin/main

# output directories, created on demand
# (out/ holds the generated DOT/PNG exports and is not removed by `clean`)
bin build out:
	mkdir -p $@

memcheck:
	valgrind --leak-check=full --track-origins=yes bin/main

# --- profiling ----------------------------------------------------------
# Callgrind counts the instructions actually executed and attributes them to
# the source line: it does not sample, so two runs give the exact same number.
# That is the only reliable way to answer "did my change reduce the work?" on
# a machine whose timing noise is +-3 ms out of ~22.
#
# ALWAYS profile at -O2: at -O0 the profile is dominated by functions that the
# real build inlines away (measured on graph_bfs: 195M instructions at -O0
# against 61M at -O2, with a different ranking of the hot spots).
#
#   make profile                                        whole program
#   make profile PROFFLAGS="-f graph_dfs -c -B"         DFS only, cache and branches
#   make profile PROFFLAGS="-f graph_dfs -s before"     store a baseline
#   make profile PROFFLAGS="-f graph_dfs -d before"     compare against it
#   tools/profile.sh --help                             every option
#
# Note: this target rebuilds at -O2 and therefore invalidates the -O0 build;
# the next plain `make` restores it.
PROFFLAGS ?=

profile: bin/cgdiff | out
	$(MAKE) --no-print-directory OPT=-O2 bin/main
	tools/profile.sh $(PROFFLAGS)

# Profile comparison tool. Standalone: it depends on nothing but libc, and is
# built at -O2 regardless of OPT since it is never the thing being debugged.
bin/cgdiff: tools/cgdiff.c | bin
	$(CC) -std=c11 -Wall -Wextra -O2 $< -o $@

# --- MST suite ------------------------------------------------------------
# Every CPU Kruskal variant on uniform, block model, power-law, geometric,
# tied and real graphs, checked against the full-sort Kruskal. Always -O2.
# The real graphs come from tools/fetch_mst_graphs.sh (skipped if missing).
#
#   make suite                       everything
#   make suite SUITE="sbm 5"         only the cases whose name contains sbm, best of 5
SUITE ?=

bin/mst_suite: bench/mst_suite.c bench/jaccard.h $(LIB) | bin
	$(CC) $(CFLAGS) $< -Lbin -lgraph -lm -o $@

# SNAP edge list -> binary graph with Jaccard weights (tools/fetch_mst_graphs.sh)
bin/snap_to_bin: tools/snap_to_bin.c bench/jaccard.h $(HDR) | bin
	$(CC) -std=gnu11 -Wall -Wextra -O2 -fopenmp -Iinclude $< -o $@

suite:
	$(MAKE) --no-print-directory OPT=-O2 bin/mst_suite
	bin/mst_suite $(SUITE)

# Large clustered graph generator (DC-SBM, Jaccard weights) for the big bench
bin/gen_mst_bin: tools/gen_mst_bin.c bench/jaccard.h $(HDR) | bin
	$(CC) -std=gnu11 -Wall -Wextra -O2 -fopenmp -Iinclude $< -lm -o $@

# Hubs with a given number of groups in their neighbourhood (hub analysis)
bin/gen_mst_hubs: tools/gen_mst_hubs.c bench/jaccard.h $(HDR) | bin
	$(CC) -std=gnu11 -Wall -Wextra -O2 -fopenmp -Iinclude $< -lm -o $@

# --- big MST bench ----------------------------------------------------------
# Every variant on graphs of 10M - 151M edges (see bench/mst_big.c;
# tools/fetch_mst_graphs.sh big fetches and generates them). BIGFLAGS is
# compiled into src/mst.c, so the bench is always relinked:
#
#   make big                                              defaults
#   make big BIG="orkut 5"                                one graph, best of 5
#   make big BIGFLAGS="-DKB_K=8"                          K-best with 8 slots per star
BIG      ?=
BIGFLAGS ?=

big:
	$(MAKE) --no-print-directory OPT=-O2 $(LIB)
	$(CC) -std=c11 -Wall -Wextra -g -Iinclude -O2 $(BIGFLAGS) -DBIGFLAGS='"$(BIGFLAGS)"' \
		bench/mst_big.c src/mst.c \
		$(filter-out build/mst.o,$(OBJ)) -lm -o bin/mst_big
	bin/mst_big $(BIG)

clean:
	rm -rf build bin

.PHONY: all test run clean memcheck profile suite big
