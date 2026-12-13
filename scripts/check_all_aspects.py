#!/usr/bin/env python3
import pathlib
import statistics
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import run_benchmarks as rb


def check_all_aspects(flag_sets, runs=50):
    gcc_bin, _ = rb.discover_latest_compiler("gcc")
    clang_bin, _ = rb.discover_latest_compiler("clang")
    compilers = [("gcc", gcc_bin), ("clang", clang_bin)]
    opt_levels = ["-O0", "-O1", "-O2", "-O3"]
    src_path = REPO / "magichex.c"

    with tempfile.TemporaryDirectory() as td:
        td_path = pathlib.Path(td)
        harness_src = td_path / "testset_runner.c"
        harness_bin = td_path / "testset_runner"
        harness_src.write_text(rb.HARNESS_C_SOURCE, encoding="utf-8")
        subprocess.run([gcc_bin, "-O2", "-Wall", str(harness_src), "-o", str(harness_bin)], check=True)

        bins = {}
        for label, flags in flag_sets:
            for fam, cc_bin in compilers:
                for opt in opt_levels:
                    out_bin = td_path / f"bin_{label}_{fam}_{opt.lstrip('-')}"
                    subprocess.run([cc_bin, "-Wall", opt, *flags, str(src_path), "-o", str(out_bin)], check=True)
                    bins[(label, fam, opt)] = out_bin

        for aspect, perf_ev, fmt_kind in rb.ASPECT_CONFIG:
            scen_file = REPO / "tests" / f"{aspect}.txt"
            scenarios = rb.load_scenarios(scen_file)
            print(f"\n=== Aspect: {aspect} ===")
            base_vals = {}
            for label, flags in flag_sets:
                print(f"  [{label}]")
                for fam, _ in compilers:
                    parts = []
                    for opt in opt_levels:
                        b = bins[(label, fam, opt)]
                        ok, reason = rb.verify_binary_on_scenarios(b, scenarios)
                        if not ok:
                            parts.append(f"{opt}:VERIFY_ERR({reason})")
                            continue
                        p_run = subprocess.run(
                            [str(harness_bin), str(b), str(scen_file), aspect, str(runs)],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                        )
                        if p_run.returncode != 0:
                            parts.append(f"{opt}:ERR({p_run.returncode})")
                            continue
                        samples = [float(ln.strip()) for ln in p_run.stdout.splitlines() if ln.strip()]
                        m = statistics.mean(samples)
                        if label == flag_sets[0][0]:
                            base_vals[(fam, opt)] = m
                            parts.append(f"{opt}:{m:.4g}")
                        else:
                            bm = base_vals[(fam, opt)]
                            pct = ((m - bm) / bm * 100.0) if bm > 0 else 0.0
                            parts.append(f"{opt}:{m:.4g}({pct:+.1f}%)")
                    print(f"    {fam:5s}: " + " | ".join(parts))


if __name__ == "__main__":
    base = ["-DNDEBUG", "-march=native", "-funroll-loops", "-flto", "-fomit-frame-pointer", "-static"]
    check_all_aspects([
        ("baseline", []),
        ("base", base),
        ("base+CUTOFF=22", base + ["-DCUTOFF=22"]),
    ], runs=40)
