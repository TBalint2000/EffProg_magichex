#!/usr/bin/env python3
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import eval_flags as ef

candidates = [
    ("baseline", []),
    ("march=native+unroll", ["-march=native", "-funroll-loops"]),
    ("march=native+unroll+omitfp", ["-march=native", "-funroll-loops", "-fomit-frame-pointer"]),
    ("march=native+unroll+static", ["-march=native", "-funroll-loops", "-static"]),
    ("march=native+unroll+omitfp+static", ["-march=native", "-funroll-loops", "-fomit-frame-pointer", "-static"]),
    ("march=native+unroll+lto+static", ["-march=native", "-funroll-loops", "-flto", "-static"]),
    ("NDEBUG+march=native+unroll+omitfp+static", ["-DNDEBUG", "-march=native", "-funroll-loops", "-fomit-frame-pointer", "-static"]),
    ("NDEBUG+march=native+unroll+lto+omitfp+static", ["-DNDEBUG", "-march=native", "-funroll-loops", "-flto", "-fomit-frame-pointer", "-static"]),
    ("NDEBUG+march=native+lto+omitfp+static", ["-DNDEBUG", "-march=native", "-flto", "-fomit-frame-pointer", "-static"]),
    ("CUTOFF=1", ["-DCUTOFF=1"]),
    ("CUTOFF=3", ["-DCUTOFF=3"]),
    ("CUTOFF=4", ["-DCUTOFF=4"]),
    ("CUTOFF=5", ["-DCUTOFF=5"]),
    ("CUTOFF=6", ["-DCUTOFF=6"]),
    ("CUTOFF=8", ["-DCUTOFF=8"]),
    ("CUTOFF=16", ["-DCUTOFF=16"]),
]

ef.bench_flags(candidates, runs=150)
