**What to change:**
- Drop Var.id (replace v->id >= 0 padding checks with v->lo <= v->hi, since padding slots already have lo = 1, hi = 0; keep debug assertions consistent).
- Change lo and hi from long (8 B on x86-64) to int (4 B; C89/egcs-safe and fits all test orders up to n = 220, d = 500, where values reach ~292k).
- sizeof(Var) drops from 24 B → 8 B (3× smaller). Frame sizes for n = 24, 26 drop from 53 / 62 KiB to 17.7 / 20.8 KiB (now fitting inside g0's 48 KiB L1d cache).

**Expected results (vs main, gcc/clang -O3):**
- l1_cache_misses: −99%+ (~10.7M → ~5k–15k, matching 32-bit egcs)
- llc_cache_misses: −50% to −65% (3× smaller grid on n = 180, 220)
- cycles / time: −10% to −25% (3× fewer bytes copied in memmove, better cache density)
- instructions: −5% to −15%
- egcs: smaller delta (already 32-bit, so Var shrinks 12 B → 8 B).