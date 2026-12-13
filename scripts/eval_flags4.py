#!/usr/bin/env python3
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import eval_flags as ef

base = ["-DNDEBUG", "-march=native", "-funroll-loops", "-flto", "-fomit-frame-pointer", "-static"]

candidates = [
    ("baseline", []),
    ("base", base),
    ("base + cf-protection=none", base + ["-fcf-protection=none"]),
    ("base + visibility=hidden", base + ["-fvisibility=hidden"]),
    ("base + no-stack-clash", base + ["-fno-stack-clash-protection"]),
    ("base + no-unwind", base + ["-fno-unwind-tables", "-fno-asynchronous-unwind-tables"]),
    ("base + sibcalls", base + ["-foptimize-sibling-calls"]),
    ("base + inline-all-stringops", base + ["-minline-all-stringops"]),
    ("base + no-tree-vectorize", base + ["-fno-tree-vectorize"]),
    ("base + CUTOFF=18", base + ["-DCUTOFF=18"]),
    ("base + CUTOFF=20", base + ["-DCUTOFF=20"]),
    ("base + CUTOFF=22", base + ["-DCUTOFF=22"]),
    ("base + CUTOFF=24", base + ["-DCUTOFF=24"]),
    ("base + CUTOFF=26", base + ["-DCUTOFF=26"]),
    ("base + CUTOFF=28", base + ["-DCUTOFF=28"]),
]

ef.bench_flags(candidates, runs=150)
