#!/usr/bin/env python3
import pathlib
import statistics
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import run_benchmarks as rb


def bench_flags(flag_sets, runs=200):
    gcc_bin, _ = rb.discover_latest_compiler("gcc")
    clang_bin, _ = rb.discover_latest_compiler("clang")
    compilers = [("gcc", gcc_bin), ("clang", clang_bin)]
    opt_levels = ["-O0", "-O1", "-O2", "-O3"]
    scen_file = REPO / "tests" / "cycles.txt"
    scenarios = rb.load_scenarios(scen_file)
    src_path = REPO / "magichex.c"

    with tempfile.TemporaryDirectory() as td:
        td_path = pathlib.Path(td)
        harness_src = td_path / "testset_runner.c"
        harness_bin = td_path / "testset_runner"
        harness_src.write_text(rb.HARNESS_C_SOURCE, encoding="utf-8")
        subprocess.run(
            [gcc_bin, "-O2", "-Wall", str(harness_src), "-o", str(harness_bin)],
            check=True,
        )

        baseline = None
        for label, flags in flag_sets:
            row = {}
            for fam, cc_bin in compilers:
                for opt in opt_levels:
                    out_bin = td_path / f"bin_{fam}_{opt.lstrip('-')}"
                    cmd = [cc_bin, "-Wall", opt, *flags, str(src_path), "-o", str(out_bin)]
                    p_cc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
                    if p_cc.returncode != 0:
                        row[(fam, opt)] = ("COMPILE_ERR", 0.0)
                        continue
                    ok, reason = rb.verify_binary_on_scenarios(out_bin, scenarios)
                    if not ok:
                        row[(fam, opt)] = (f"VERIFY_ERR:{reason}", 0.0)
                        continue
                    p_run = subprocess.run(
                        [str(harness_bin), str(out_bin), str(scen_file), "cycles", str(runs)],
                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                    )
                    if p_run.returncode != 0:
                        row[(fam, opt)] = ("RUN_ERR", 0.0)
                        continue
                    samples = [float(ln.strip()) for ln in p_run.stdout.splitlines() if ln.strip()]
                    mean = statistics.mean(samples)
                    std = statistics.stdev(samples) if len(samples) > 1 else 0.0
                    row[(fam, opt)] = (mean, std)

            if baseline is None:
                baseline = row

            print(f"\n=== {label}: {flags} ===")
            for fam, _ in compilers:
                parts = []
                for opt in opt_levels:
                    m, s = row[(fam, opt)]
                    if isinstance(m, str):
                        parts.append(f"{opt}:{m}")
                    else:
                        bm, _ = baseline[(fam, opt)]
                        pct = ((m - bm) / bm * 100.0) if isinstance(bm, float) and bm > 0 else 0.0
                        parts.append(f"{opt}:{m/1e6:.3f}M({pct:+.1f}%)")
                print(f"  {fam:5s}: " + " | ".join(parts))


if __name__ == "__main__":
    candidates = [
        ("baseline", []),
        ("NDEBUG", ["-DNDEBUG"]),
        ("march=native", ["-march=native"]),
        ("mtune=native", ["-mtune=native"]),
        ("NDEBUG+march=native", ["-DNDEBUG", "-march=native"]),
        ("NDEBUG+march=native+omitfp", ["-DNDEBUG", "-march=native", "-fomit-frame-pointer"]),
        ("NDEBUG+march=native+nostackprot", ["-DNDEBUG", "-march=native", "-fno-stack-protector"]),
        ("NDEBUG+march=native+nopie", ["-DNDEBUG", "-march=native", "-fno-PIE", "-no-pie"]),
        ("NDEBUG+march=native+noplt", ["-DNDEBUG", "-march=native", "-fno-plt"]),
        ("NDEBUG+march=native+noseminterp", ["-DNDEBUG", "-march=native", "-fno-semantic-interposition"]),
        ("NDEBUG+march=native+unroll", ["-DNDEBUG", "-march=native", "-funroll-loops"]),
        ("NDEBUG+march=native+lto", ["-DNDEBUG", "-march=native", "-flto"]),
        ("NDEBUG+march=native+inline", ["-DNDEBUG", "-march=native", "-finline-functions"]),
        ("NDEBUG+march=native+strictalias", ["-DNDEBUG", "-march=native", "-fstrict-aliasing"]),
        ("NDEBUG+march=native+align32", ["-DNDEBUG", "-march=native", "-falign-functions=32", "-falign-loops=32"]),
        ("NDEBUG+march=native+vec128", ["-DNDEBUG", "-march=native", "-mprefer-vector-width=128"]),
        ("NDEBUG+march=native+vec256", ["-DNDEBUG", "-march=native", "-mprefer-vector-width=256"]),
        ("NDEBUG+march=native+vec512", ["-DNDEBUG", "-march=native", "-mprefer-vector-width=512"]),
        ("NDEBUG+march=native+static", ["-DNDEBUG", "-march=native", "-static"]),
    ]
    bench_flags(candidates, runs=150)
