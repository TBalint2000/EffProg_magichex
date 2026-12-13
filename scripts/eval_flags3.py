#!/usr/bin/env python3
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import eval_flags as ef

base = ["-DNDEBUG", "-march=native", "-funroll-loops", "-flto", "-fomit-frame-pointer", "-static"]

candidates = [
    ("baseline", []),
    ("base", base),
    ("base - NDEBUG", [f for f in base if f != "-DNDEBUG"]),
    ("base - march=native", [f for f in base if f != "-march=native"]),
    ("base - funroll-loops", [f for f in base if f != "-funroll-loops"]),
    ("base - flto", [f for f in base if f != "-flto"]),
    ("base - fomit-frame-pointer", [f for f in base if f != "-fomit-frame-pointer"]),
    ("base - static", [f for f in base if f != "-static"]),
    ("base + nostackprot", base + ["-fno-stack-protector"]),
    ("base + noplt", base + ["-fno-plt"]),
    ("base + noseminterp", base + ["-fno-semantic-interposition"]),
    ("base + strictalias", base + ["-fstrict-aliasing"]),
    ("base + inline", base + ["-finline-functions"]),
    ("base + peel", base + ["-fpeel-loops"]),
    ("base + mergeconst", base + ["-fmerge-all-constants"]),
    ("base + nounwind", base + ["-fno-asynchronous-unwind-tables"]),
    ("base + strip", base + ["-s"]),
    ("base + gc-sections", base + ["-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]),
    ("base + align16", base + ["-falign-functions=16", "-falign-loops=16"]),
    ("base + align32", base + ["-falign-functions=32", "-falign-loops=32"]),
    ("base + vec256", base + ["-mprefer-vector-width=256"]),
    ("base + vec512", base + ["-mprefer-vector-width=512"]),
    ("base + CUTOFF=16", base + ["-DCUTOFF=16"]),
    ("base + CUTOFF=24", base + ["-DCUTOFF=24"]),
    ("base + CUTOFF=32", base + ["-DCUTOFF=32"]),
    ("base + CUTOFF=40", base + ["-DCUTOFF=40"]),
]

ef.bench_flags(candidates, runs=150)
