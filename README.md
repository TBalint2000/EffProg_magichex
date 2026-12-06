# EffProg_magichex

Efficient Programs PR – Magic Hexagon optimization project.

## Benchmarking with `make`

Running `make` executes the automated measurement and documentation workflow (`scripts/run_benchmarks.py`):

1. **Build:** Detects the latest installed `gcc`, `clang`, and `egcs` versions and compiles `magichex.c` with `-O0`, `-O1`, `-O2`, and `-O3` (applying temporary C99-to-GNU89 lowering for `egcs` without modifying `magichex.c`).
2. **Verify & Measure:** Runs each aspect's dedicated test set in `tests/<aspect>.txt` (`cycles`, `instructions`, `cpi`, `l1_cache_misses`, `llc_cache_misses`, `branches`, `branch_misses`, `time`), verifies solution counts, and computes `mean +- stddev` over `RUNS` repetitions (default `1000`).
3. **Document & Clean:** Upserts the row for the current git branch (or explicit `OPT` name) into `results/<aspect>.csv` (appending new rows or replacing only the matching row, keeping all other rows intact) and deletes all temporary build artifacts.

### Common Commands

```bash
make                       # Full run (all compilers -O0..-O3, all aspects, current git branch name)
make OPT=<name>            # Full run under an explicit optimization name (alias: NAME=<name>)
make reduced               # Reduced evaluation: gcc -O0 only (other CSV columns set to N/A)
make REDUCED=1 OPT=<name>  # Same reduced mode via flag (combinable with any target)
make cycles                # Measure only one aspect (cycles, instructions, cpi, l1_cache_misses, llc_cache_misses, branches, branch_misses, time)
make RUNS=100              # Override repetition count (e.g., make reduced RUNS=100)
make compilers             # Print latest detected gcc, clang, and egcs versions
```

---

## Workflow & Timeline

We have 9 days: 4 days of experiments, 2 days of merging, 1 day for slides, and a full trial run on Sunday. Numbers are frozen on Friday evening, and the talk is on **Monday, 14 December, 16:15, EI 2** (attendance required).

To keep this achievable:
- Every working step is merged into `main` right away.
- Slides are drafted along the way (1 slide per finished step each evening).
- Daily 15-minute check-in every evening.
- A step that does not work by Wednesday evening is not a lost step: it goes into the talk as an attempt that failed, with our explanation of why.

### Phases & Gates

1. **Sat 5 Dec – Setup** *(Gate: all can measure)*
   - A creates the repo with the original `magichex.c`, `Makefile`, `reference-output`, `bench.sh` (runs `make measure`, then 5 runs of `perf stat`, appends a CSV row), `results.csv` header, and a shared slide template.
   - A posts the `-O3` baseline from `g0`. Everyone builds and runs it on `g0`.
2. **Sun 6 – Wed 9 Dec – Experiments** *(Gate Wed evening: every track has at least 2 measured steps)*
   - Each track works on its own branch. Do the safe step first, the risky one after.
   - A step that passes `make measure` and is faster gets merged into `main` the same day.
   - Each evening: add 1 slide per finished step to the shared deck.
3. **Thu 10 – Fri 11 Dec – Final Merge & Measurements** *(Gate Fri evening: final numbers frozen)*
   - A merges what is left in the fixed merge order and measures the cumulative table; track owners help with conflicts.
   - Rerun compiler flags and PGO on the final code.
4. **Sat 12 Dec – Slides**
   - Finish the slides, put in the final numbers and the cumulative chart. Final slides for each track due Saturday evening.
5. **Sun 13 Dec – Full Trial Run**
   - All 5 presenters, timed to 18 minutes, in the afternoon; fixes in the evening.
6. **Mon 14 Dec, 16:15, EI 2 – Talk**
   - Attendance is required.

---

## Optimization Loop & Rules

### The Loop for Every Single Optimization Step
1. Write down in `results.csv` what you change and what you **expect** (e.g., `"-30 % cycles, fewer L1 misses"`) before you measure.
2. Make one small change, one commit.
3. Run `bench.sh` on `g0`: `make measure` must pass, then 5 runs of `perf stat`.
4. Add the row to `results.csv`: `commit hash, step, expected, cycles:u, instructions:u, branch-misses, L1 misses, leaves, time`.
5. If the result differs from what you expected, write one line on why (check with `perf record` / `perf annotate`).
6. Failed steps stay in the table; revert the code but keep the result.

### Merge Order
`search order` → `data layout` → `propagation` → `alldifferent` → `compiler flags and PGO` (last).

Steps are merged into `main` as soon as they work, following this order where possible. C and D both change `solve()`, and C builds on E's data layout: they agree on Saturday on who touches what.

### Measuring Rules
- Always measure on `g0`, never on laptops.
- Check `uptime` first and avoid measuring while others load the machine.
- Report the mean of 5 runs with the spread.

---

## Tracks & Responsibilities

Each person owns one track, measures it, and presents it.

| Name | Track | Code it touches | Talk slot |
| :--- | :--- | :--- | :--- |
| *(name)* | **A** – Measurement, integration, compiler | `Makefile`, `bench.sh`, merges | Intro, method, flags/PGO, final numbers |
| *(name)* | **B** – Search order and bisection | `labeling()` | ~2.5 min |
| *(name)* | **C** – Propagation in `solve()` | line-sum part of `solve()` | ~2.5 min |
| *(name)* | **D** – alldifferent | occupation part of `solve()` | ~2.5 min |
| *(name)* | **E** – Data layout and backtracking | `Var`, `makehexagon()`, copying in `labeling()` | ~2.5 min |

### Track Checklists

#### A – Measurement, integration, compiler
- [ ] **Sat:** Repo with original files, `bench.sh`, `results.csv` header, slide template; `-O3` baseline on `g0` posted in the group.
- [ ] **Sun–Wed:** Compiler steps on the baseline: `-march=native`, `-DNDEBUG`, LTO, PGO (`-fprofile-generate` / `-fprofile-use`), `gcc` vs `clang`. Merge others' finished steps into `main` each day.
- [ ] **Thu–Fri:** Merge what is left, measure the cumulative table, rerun flags and PGO on the final code, freeze Friday evening.
- [ ] **Sat:** Intro, method, and results slides, with one cumulative chart.

#### B – Search order and bisection
- [ ] **Sat:** Skim `group05`'s `hexagon.pdf` and `group03`'s slides; note their leaf counts.
- [ ] **Sun:** Corners first + spiral order (known big win: 15.8M → 2.27M leaves in 2023).
- [ ] **Mon:** Bisection of value ranges; try 2–3 cut-off values.
- [ ] **Tue–Wed:** One new idea of our own, e.g. smallest-domain-first; report leaves and cycles.

#### C – Propagation in `solve()`
- [ ] **Sun–Mon:** Precompute the cell lists of all lines once, instead of recomputing pointers and `min` / `max` on every pass.
- [ ] **Tue–Wed:** Re-evaluate only lines that contain a changed variable (a dirty flag per line), and handle all pending changes before restarting.
- [ ] Run `perf annotate` before and after, for one slide on where the cycles go.

#### D – alldifferent
- [ ] **Sun–Tue:** Replace the `occupation` array with a 64-bit bitmask of used values (`H = 37` for order 4, fits); find the next free value with `__builtin_ctzll`.
- [ ] **Wed** *(only if bitmask is done)*: Simple stronger pruning (e.g., a value that only one variable can still take gets fixed). Full Lopez-Ortiz / Régin algorithm goes in the talk as future work.
- [ ] Compare leaves saved vs extra cycles per node.

#### E – Data layout and backtracking
- [ ] **Sun:** Shrink `Var` to `int8_t` `lo`/`hi` and drop the `id` field in release builds.
- [ ] **Mon–Tue:** Store only the `H` real cells instead of the $(2n-1)^2$ grid with padding, with index tables for the lines. Agree on the new layout with C on Saturday, since C uses it.
- [ ] **Wed:** `memcpy` of the smaller array vs a trail of changed bounds undone on backtrack.

---

## Presentation Outline (18 min)

The talk follows the merge order, so the cumulative numbers grow from slide to slide and each person presents their own track.

| Part | Who | Minutes | Content |
| :--- | :--- | :--- | :--- |
| Problem and baseline | A | 1.5 | Magic hexagon, how `solve()` and `labeling()` work, `-O3` baseline on `g0` |
| Method | A | 1 | Benchmark, 5 runs, correctness check, expected-vs-actual table |
| Search order and bisection | B | 2.5 | Leaves visited per ordering; what we took from 2023 |
| Propagation | C | 2.5 | Incremental line sums; cycles before/after |
| alldifferent | D | 2.5 | Bitmask vs stronger pruning: leaves vs cost per node |
| Data layout and trail | E | 2.5 | Smaller `Var`, no padding, trail vs copy; cache misses |
| Compiler and PGO | A | 1.5 | Flags measured against `-O3`, not `-O0` |
| Results | A | 2 | Cumulative chart, final speedup, a larger problem only if there is time |
| Surprises | all | 2 | The 2–3 steps that went most differently from what we expected |

After the talk, we optionally publish the repo link in `/nfs/unsafe/httpd/ftp/pub/anton/lvas/effizienz-abgaben/2026w/` on `g0` (not graded).
