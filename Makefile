# Efficient Programs - Magic Hexagon Optimization & Benchmarking Makefile
#
# Usage:
#   make                       # Measure all aspects using current git branch name
#   make REDUCED=1             # Reduced evaluation: only gcc -O0 (other CSV columns set to N/A)
#   make reduced               # Convenience target equivalent to 'make REDUCED=1'
#   make OPT=spiral_order      # Measure all aspects under explicit optimization name
#   make NAME=bitmask_alldiff  # Alias for OPT=...
#   make cycles                # Measure and update only a single aspect (e.g., results/cycles.csv)
#   make cycles REDUCED=1      # Single aspect, gcc -O0 only
#   make RUNS=50 OPT=test_step # Override repetition count if needed
#   make compilers             # Show latest detected gcc, clang, and egcs versions

SHELL := /bin/bash

SRC         := magichex.c
TESTS_DIR   := tests
RESULTS_DIR := results
BUILD_DIR   := .bench_tmp
BENCH_SCRIPT := scripts/run_benchmarks.py

# Repetitions per (compiler_option, aspect_testset) for mean +- stddev
RUNS ?= 1000

# Set REDUCED=1 (or run 'make reduced') to only benchmark gcc -O0
REDUCED ?= 0
ifeq ($(REDUCED),1)
  BENCH_EXTRA_FLAGS := --reduced
else
  BENCH_EXTRA_FLAGS :=
endif

# Optimization row name: explicit OPT / OPT_NAME / NAME, or current git branch
GIT_BRANCH := $(shell git rev-parse --abbrev-ref HEAD 2>/dev/null)
ifeq ($(GIT_BRANCH),HEAD)
  GIT_BRANCH := detached-$(shell git rev-parse --short HEAD 2>/dev/null || echo unknown)
endif
ifeq ($(strip $(GIT_BRANCH)),)
  GIT_BRANCH := main
endif
OPT ?= $(or $(strip $(OPT_NAME)),$(strip $(NAME)),$(GIT_BRANCH))

# Measured aspects (each has tests/<aspect>.txt -> results/<aspect>.csv)
ASPECTS := \
	cycles \
	instructions \
	cpi \
	l1_cache_misses \
	llc_cache_misses \
	branches \
	branch_misses \
	time

# Legacy settings preserved for standalone manual targets (measure, test1, test2, dist)
FILES   = HEADER.html Makefile magichex.c reference-output
CFLAGS  = -Wall -O3
LDFLAGS = -g

.PHONY: all benchmark reduced $(ASPECTS) compilers clean test1 test2 measure nocheck dist

# Default target: run all aspect test sets across all compiler options, update results/*.csv, and clean up
all: benchmark
	@$(MAKE) --no-print-directory clean

# Reduced evaluation target: only compile and benchmark gcc -O0, then clean up
reduced:
	@$(MAKE) --no-print-directory all REDUCED=1

benchmark: $(SRC) $(BENCH_SCRIPT) $(addprefix $(TESTS_DIR)/,$(addsuffix .txt,$(ASPECTS)))
	@python3 "$(BENCH_SCRIPT)" \
		--src "$(SRC)" \
		--tests-dir "$(TESTS_DIR)" \
		--results-dir "$(RESULTS_DIR)" \
		--build-dir "$(BUILD_DIR)" \
		--opt-name "$(OPT)" \
		--runs "$(RUNS)" \
		$(BENCH_EXTRA_FLAGS)

# Individual aspect targets (each updates only results/<aspect>.csv and cleans up)
$(ASPECTS): %: $(SRC) $(BENCH_SCRIPT) $(TESTS_DIR)/%.txt
	@python3 "$(BENCH_SCRIPT)" \
		--src "$(SRC)" \
		--tests-dir "$(TESTS_DIR)" \
		--results-dir "$(RESULTS_DIR)" \
		--build-dir "$(BUILD_DIR)" \
		--opt-name "$(OPT)" \
		--runs "$(RUNS)" \
		--aspects "$@" \
		$(BENCH_EXTRA_FLAGS)
	@$(MAKE) --no-print-directory clean

compilers:
	@python3 "$(BENCH_SCRIPT)" --print-compilers

# Clean all compiled binaries, object files, and temporary benchmark files (preserves results/)
clean:
	rm -rf "$(BUILD_DIR)" magichex magichex.o *.o perf.data perf.data.old

# --- Legacy standalone targets from baseline ---
magichex: magichex.o
	$(CC) $(LDFLAGS) -o $@ $^

test1: magichex
	./magichex 3 2

test2: magichex
	./magichex 3 0

measure: magichex
	perf stat -e cycles:u -e instructions:u -e branches:u -e branch-misses:u -e L1-dcache-load-misses:u ./magichex 4 3 14 33 30 34 39 6 24 20 |\
	grep -v solution| \
	awk '/^leafs visited:/ {printf("\0")} /^leafs visited:/,/^$$/ {next} 1'|\
	sort -z|\
	tr '\0' '\n\n' |\
	diff -u reference-output -

nocheck: magichex
	perf stat -e cycles:u -e instructions:u -e branches:u -e branch-misses:u -e L1-dcache-load-misses:u ./magichex 4 3 14 33 30 34 39 6 24 20

dist:
	mkdir effizienz-aufgabe23
	cp -p $(FILES) effizienz-aufgabe23
	tar cfz effizienz-aufgabe23.tar.gz effizienz-aufgabe23
	rm -rf effizienz-aufgabe23
