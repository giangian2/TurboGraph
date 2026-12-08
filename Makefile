CC      = gcc

# Optimization level, overridable from the command line:
#   make            ordinary build, -O0, easy to step through
#   make OPT=-O2    optimized build, required for profiling and measuring
# Changing OPT invalidates the objects already compiled (see $(OPTSTAMP)
# below), so build/ can never end up holding a mix of the two.
OPT     ?= -O0

# Structured debug logging (see include/Debug.h), off by default:
#   make            LOG_DEBUG/LOG_ERROR compile to nothing
#   make DEBUG=1    -DDEBUG, every LOG_DEBUG/LOG_ERROR prints to stderr
DEBUG   ?= 0
CFLAGS  = -std=c11 -Wall -Wextra -g -pthread -Iinclude $(OPT)
ifeq ($(DEBUG),1)
CFLAGS += -DDEBUG
endif

# library sources
# DHeap.h, UnionFInd.h and Sorting.h are single headers: nothing to compile
SRC = src/graph.c src/list.c src/star_impl.c src/matrix_impl.c \
      src/importer.c src/mst.c
HDR = $(wildcard include/*.h) $(wildcard src/*.h)
OBJ = $(SRC:src/%.c=build/%.o)
LIB = bin/libgraph.a

# Witness of the optimization level (and DEBUG setting) build/ was produced
# with: the file name embeds both, so switching either means it does not
# exist, the rule fires and throws the stale objects away before recompiling.
OPTSTAMP = build/.opt$(subst -,,$(OPT))-debug$(DEBUG)

all: $(LIB) bin/mst_suite

$(LIB): $(OBJ) | bin
	ar rcs $@ $^

build/%.o: src/%.c $(HDR) $(OPTSTAMP) | build
	$(CC) $(CFLAGS) -c $< -o $@

$(OPTSTAMP): | build
	rm -f build/*.o build/.opt* $(LIB)
	touch $@

# output directories, created on demand
bin build:
	mkdir -p $@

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
	$(CC) -std=c11 -Wall -Wextra -g -pthread -Iinclude -O2 $(BIGFLAGS) -DBIGFLAGS='"$(BIGFLAGS)"' \
		bench/mst_big.c src/mst.c \
		$(filter-out build/mst.o,$(OBJ)) -lm -o bin/mst_big
	bin/mst_big $(BIG)

clean:
	rm -rf build bin

.PHONY: all clean suite big
