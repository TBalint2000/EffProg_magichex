#!/usr/bin/env python3
"""
Profile-Guided Optimization (PGO) build & benchmark script for magichex.c,
trained on the cycles dataset (tests/cycles.txt).
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR))
import run_benchmarks as rb


def find_llvm_profdata(clang_bin: Optional[str]) -> Optional[str]:
    candidates = ["llvm-profdata"]
    if clang_bin:
        ver = rb.extract_compiler_version(clang_bin)
        if ver:
            candidates.insert(0, f"llvm-profdata-{ver.split('.')[0]}")
    for name in candidates:
        path = shutil.which(name)
        if path:
            return path
    return None


def build_pgo_binary(
    fam: str,
    cc_bin: str,
    opt_flag: str,
    src_path: Path,
    out_bin: Path,
    prof_dir: Path,
    scenarios: List[tuple],
    extra_cflags: List[str],
    llvm_profdata: Optional[str],
) -> Optional[str]:
    """Compile with instrumentation, train on scenarios, and recompile with PGO."""
    prof_dir.mkdir(parents=True, exist_ok=True)
    common = [cc_bin, "-Wall", opt_flag, *extra_cflags]

    # 1. Instrumented build (reuse out_bin path so GCC .gcda name matches step 3)
    p_gen = subprocess.run(
        [*common, f"-fprofile-generate={prof_dir}", str(src_path), "-o", str(out_bin)],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    if p_gen.returncode != 0:
        return f"instrument build failed: {p_gen.stderr.strip()}"

    # 2. Training run on the cycles dataset
    for idx, (_, args) in enumerate(scenarios):
        env = os.environ.copy()
        if fam == "clang":
            env["LLVM_PROFILE_FILE"] = str(prof_dir / f"run_{idx}_%p.profraw")
        p_train = subprocess.run(
            [str(out_bin)] + args,
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, env=env, text=True,
        )
        if p_train.returncode != 0:
            return f"training run failed: {p_train.stderr.strip()}"

    # 3. Profile-guided rebuild
    if fam == "clang":
        if not llvm_profdata:
            return "llvm-profdata not found"
        raw_files = sorted(str(p) for p in prof_dir.glob("*.profraw"))
        if not raw_files:
            return "no .profraw files generated"
        prof_use_arg = prof_dir / "merged.profdata"
        p_merge = subprocess.run(
            [llvm_profdata, "merge", "-output", str(prof_use_arg), *raw_files],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        if p_merge.returncode != 0:
            return f"llvm-profdata merge failed: {p_merge.stderr.strip()}"
        use_flags = [f"-fprofile-use={prof_use_arg}"]
    else:
        use_flags = [f"-fprofile-use={prof_dir}", "-fprofile-correction"]

    p_use = subprocess.run(
        [*common, *use_flags, str(src_path), "-o", str(out_bin)],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    if p_use.returncode != 0:
        return f"PGO rebuild failed: {p_use.stderr.strip()}"
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description="Run PGO trained on tests/cycles.txt.")
    parser.add_argument("--src", default="magichex.c", help="C source file")
    parser.add_argument("--scenarios", default="tests/cycles.txt", help="Training scenarios file")
    parser.add_argument("--tests-dir", default="tests", help="Directory with <aspect>.txt files")
    parser.add_argument("--results-dir", default="results", help="Output directory for <aspect>.csv")
    parser.add_argument("--runs", type=int, default=500, help="Benchmark repetitions (default: 500)")
    parser.add_argument("--opt-levels", nargs="+", default=rb.OPT_LEVELS, help="Optimization flags")
    parser.add_argument(
        "--aspects", nargs="+", default=["cycles"],
        help="Aspects to measure (default: cycles; pass 'all' for all aspects)",
    )
    parser.add_argument("--opt-name", default="final-pgo", help="CSV row name if --update-csv is set")
    parser.add_argument("--update-csv", action="store_true", help="Write rows to results/<aspect>.csv")
    parser.add_argument("--out-bin", default="", help="Optional path to save fastest cycles binary")
    args = parser.parse_args()

    repo_dir = Path.cwd()
    src_path = (repo_dir / args.src).resolve()
    train_file = (repo_dir / args.scenarios).resolve()
    tests_dir = (repo_dir / args.tests_dir).resolve()
    results_dir = (repo_dir / args.results_dir).resolve()
    train_scenarios = rb.load_scenarios(train_file)

    if "all" in args.aspects:
        selected_aspects = rb.ASPECT_CONFIG
    else:
        wanted = set(args.aspects)
        selected_aspects = [a for a in rb.ASPECT_CONFIG if a[0] in wanted]
        if not selected_aspects:
            print(f"Error: no matching aspects in {args.aspects}", file=sys.stderr)
            return 1

    compilers = {fam: rb.discover_latest_compiler(fam) for fam in rb.COMPILER_FAMILIES}
    llvm_profdata = find_llvm_profdata(compilers["clang"][0])
    host_cc = compilers["gcc"][0] or compilers["clang"][0] or shutil.which("cc")
    if not host_cc:
        print("Error: no C compiler found.", file=sys.stderr)
        return 1

    print(f"=== PGO Benchmark (training on {train_file.relative_to(repo_dir)}) ===")
    print(f"EXTRA_CFLAGS : {rb.EXTRA_CFLAGS}")
    print(f"Runs         : {args.runs}")

    headers = ["optimization"]
    col_specs: List[Tuple[str, str, Optional[str]]] = []
    for fam in rb.COMPILER_FAMILIES:
        cc_bin, ver_str = compilers[fam]
        ver_label = ver_str or "N/A"
        for opt_flag in rb.OPT_LEVELS:
            headers.append(f"{fam} ({ver_label}) {opt_flag}")
            col_specs.append((fam, opt_flag, cc_bin))

    with tempfile.TemporaryDirectory(prefix="magichex_pgo_") as tmp:
        tmp_dir = Path(tmp)
        harness_src = tmp_dir / "testset_runner.c"
        harness_bin = tmp_dir / "testset_runner"
        harness_src.write_text(rb.HARNESS_C_SOURCE, encoding="utf-8")
        subprocess.run([host_cc, "-O2", "-Wall", str(harness_src), "-o", str(harness_bin)], check=True)

        compiled_bins: Dict[Tuple[str, str], Optional[Path]] = {}
        for fam, opt_flag, cc_bin in col_specs:
            if opt_flag not in args.opt_levels or not cc_bin:
                compiled_bins[(fam, opt_flag)] = None
                continue
            out_bin = tmp_dir / f"magichex_{fam}_{opt_flag.lstrip('-')}"
            prof_dir = tmp_dir / f"prof_{fam}_{opt_flag.lstrip('-')}"
            err = build_pgo_binary(
                fam, cc_bin, opt_flag, src_path, out_bin, prof_dir,
                train_scenarios, rb.EXTRA_CFLAGS, llvm_profdata,
            )
            if err:
                print(f"  {fam:5s} {opt_flag}: COMPILE_ERR ({err})", file=sys.stderr)
                compiled_bins[(fam, opt_flag)] = None
            else:
                compiled_bins[(fam, opt_flag)] = out_bin

        best_cycles = None
        best_bin_path = None
        best_label = None

        for aspect, perf_ev, fmt_kind in selected_aspects:
            scen_file = tests_dir / f"{aspect}.txt"
            scenarios = rb.load_scenarios(scen_file)
            print(f"\n[Aspect: {aspect}] ({len(scenarios)} scenario(s))")

            row_values: List[str] = []
            for fam, opt_flag, cc_bin in col_specs:
                if opt_flag not in args.opt_levels or not cc_bin:
                    row_values.append("N/A")
                    continue
                target_bin = compiled_bins.get((fam, opt_flag))
                if target_bin is None:
                    row_values.append("COMPILE_ERR")
                    continue

                ok, reason = rb.verify_binary_on_scenarios(target_bin, scenarios)
                if not ok:
                    print(f"  {fam:5s} {opt_flag}: VERIFY_ERR ({reason})", file=sys.stderr)
                    row_values.append("VERIFY_ERR")
                    continue

                p_run = subprocess.run(
                    [str(harness_bin), str(target_bin), str(scen_file), aspect, str(args.runs)],
                    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                )
                samples: Optional[List[float]] = None
                if p_run.returncode == 0:
                    samples = [float(ln.strip()) for ln in p_run.stdout.splitlines() if ln.strip()]
                elif p_run.returncode == 3:
                    samples = rb.fallback_perf_stat(target_bin, scenarios, aspect, perf_ev, args.runs)

                if not samples:
                    print(f"  {fam:5s} {opt_flag}: RUN_ERR", file=sys.stderr)
                    row_values.append("RUN_ERR")
                    continue

                cell_str = rb.format_stat(samples, fmt_kind)
                row_values.append(cell_str)
                print(f"  {fam:5s} {opt_flag}: {cell_str}")

                if aspect == "cycles":
                    mean_val = sum(samples) / len(samples)
                    if best_cycles is None or mean_val < best_cycles:
                        best_cycles = mean_val
                        best_bin_path = target_bin
                        best_label = f"{fam} {opt_flag}"

            if args.update_csv:
                csv_path = results_dir / f"{aspect}.csv"
                action = rb.upsert_csv_row(csv_path, headers, args.opt_name, row_values)
                print(f"  -> {csv_path.relative_to(repo_dir)} ({action} row '{args.opt_name}')")

        if args.out_bin and best_bin_path and best_bin_path.exists():
            dest = (repo_dir / args.out_bin).resolve()
            shutil.copy2(best_bin_path, dest)
            print(f"\nSaved fastest cycles binary ({best_label}) -> {dest}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
