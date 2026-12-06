#!/usr/bin/env python3
"""
Benchmark & CSV documentation runner for Magic Hexagon optimizations.

- Discovers the latest installed version of gcc, clang, and egcs.
- Compiles magichex.c with -O0, -O1, -O2, -O3 for each available compiler.
- Validates program output (solution count) on every aspect's scenario set.
- Measures each aspect over N runs (default: 100) using Linux hardware PMU
  counters (perf_event_open with enable_on_exec=1, identical to perf stat :u,
  with automatic fallback to perf stat CLI if needed) and high-res monotonic time.
- Computes sample mean and sample standard deviation (mean +- stddev).
- Updates results/<aspect>.csv by replacing only the matching optimization row
  if present, or appending a new row if absent, without overwriting other rows.
- Cleans up all temporary build artifacts upon exit.
"""

import argparse
import csv
import math
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple

COMPILER_FAMILIES = ["gcc", "clang", "egcs"]
OPT_LEVELS = ["-O0", "-O1", "-O2", "-O3"]

ASPECT_CONFIG = [
    ("cycles",           "cycles:u",               "int"),
    ("instructions",     "instructions:u",         "int"),
    ("cpi",              "cycles:u/instructions:u","float6"),
    ("l1_cache_misses",  "L1-dcache-load-misses:u","int"),
    ("llc_cache_misses", "cache-misses:u",         "int"),
    ("branches",         "branches:u",             "int"),
    ("branch_misses",    "branch-misses:u",        "int"),
    ("time",             "duration_time",          "float6"),
]

HARNESS_C_SOURCE = r"""
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/perf_event.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int open_pmu_counter(pid_t child_pid, const char *mode) {
    struct perf_event_attr pe;
    memset(&pe, 0, sizeof(pe));
    pe.size = sizeof(pe);
    pe.disabled = 1;
    pe.enable_on_exec = 1;
    pe.exclude_kernel = 1;
    pe.exclude_hv = 1;
    pe.inherit = 1;

    if (strcmp(mode, "cycles") == 0) {
        pe.type = PERF_TYPE_HARDWARE;
        pe.config = PERF_COUNT_HW_CPU_CYCLES;
    } else if (strcmp(mode, "instructions") == 0) {
        pe.type = PERF_TYPE_HARDWARE;
        pe.config = PERF_COUNT_HW_INSTRUCTIONS;
    } else if (strcmp(mode, "branches") == 0) {
        pe.type = PERF_TYPE_HARDWARE;
        pe.config = PERF_COUNT_HW_BRANCH_INSTRUCTIONS;
    } else if (strcmp(mode, "branch_misses") == 0) {
        pe.type = PERF_TYPE_HARDWARE;
        pe.config = PERF_COUNT_HW_BRANCH_MISSES;
    } else if (strcmp(mode, "l1_cache_misses") == 0) {
        pe.type = PERF_TYPE_HW_CACHE;
        pe.config = (PERF_COUNT_HW_CACHE_L1D) |
                    (PERF_COUNT_HW_CACHE_OP_READ << 8) |
                    (PERF_COUNT_HW_CACHE_RESULT_MISS << 16);
    } else if (strcmp(mode, "llc_cache_misses") == 0) {
        pe.type = PERF_TYPE_HARDWARE;
        pe.config = PERF_COUNT_HW_CACHE_MISSES;
    } else {
        return -2;
    }

    return (int)syscall(__NR_perf_event_open, &pe, child_pid, -1, -1, 0);
}

#define MAX_SCENARIOS 32
#define MAX_ARGS 256

int main(int argc, char **argv) {
    if (argc != 5) {
        fprintf(stderr, "Usage: %s <binary> <scenarios_file> <aspect> <runs>\n", argv[0]);
        return 2;
    }
    const char *bin_path = argv[1];
    const char *scen_path = argv[2];
    const char *aspect = argv[3];
    int runs = atoi(argv[4]);
    if (runs < 1) runs = 1;

    FILE *fp = fopen(scen_path, "r");
    if (!fp) {
        perror("fopen scenarios");
        return 2;
    }

    char *scen_argv[MAX_SCENARIOS][MAX_ARGS];
    int num_scen = 0;
    char line[4096];
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || *p == '\0') continue;
        char *colon = strchr(p, ':');
        if (colon) p = colon + 1;

        int ai = 0;
        scen_argv[num_scen][ai++] = strdup(bin_path);
        char *tok = strtok(p, " \t\r\n");
        while (tok && ai < MAX_ARGS - 1) {
            scen_argv[num_scen][ai++] = strdup(tok);
            tok = strtok(NULL, " \t\r\n");
        }
        scen_argv[num_scen][ai] = NULL;
        if (ai > 1) {
            num_scen++;
            if (num_scen >= MAX_SCENARIOS) break;
        }
    }
    fclose(fp);

    if (num_scen == 0) {
        fprintf(stderr, "No scenarios found in %s\n", scen_path);
        return 2;
    }

    int devnull = open("/dev/null", O_WRONLY);
    if (devnull < 0) {
        perror("open /dev/null");
        return 2;
    }

    int is_cpi = (strcmp(aspect, "cpi") == 0);
    int is_time = (strcmp(aspect, "time") == 0);

    for (int r = 0; r < runs; r++) {
        uint64_t sum_a = 0;
        uint64_t sum_b = 0;
        double sum_sec = 0.0;

        for (int s = 0; s < num_scen; s++) {
            int sync_pipe[2];
            if (pipe2(sync_pipe, O_CLOEXEC) != 0) {
                perror("pipe2");
                return 2;
            }

            pid_t pid = fork();
            if (pid < 0) {
                perror("fork");
                return 2;
            }
            if (pid == 0) {
                close(sync_pipe[1]);
                dup2(devnull, STDOUT_FILENO);
                close(devnull);
                char ch;
                if (read(sync_pipe[0], &ch, 1) < 0) _exit(126);
                close(sync_pipe[0]);
                execv(bin_path, scen_argv[s]);
                _exit(127);
            }

            close(sync_pipe[0]);
            int fd_a = -1, fd_b = -1;
            if (is_cpi) {
                fd_a = open_pmu_counter(pid, "cycles");
                fd_b = open_pmu_counter(pid, "instructions");
                if (fd_a < 0 || fd_b < 0) {
                    close(sync_pipe[1]);
                    waitpid(pid, NULL, 0);
                    return 3; /* signal Python to fall back to perf stat CLI */
                }
            } else if (!is_time) {
                fd_a = open_pmu_counter(pid, aspect);
                if (fd_a < 0) {
                    close(sync_pipe[1]);
                    waitpid(pid, NULL, 0);
                    return 3; /* signal Python to fall back to perf stat CLI */
                }
            }

            struct timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            if (write(sync_pipe[1], "G", 1) != 1) {
                perror("write sync");
                return 2;
            }
            close(sync_pipe[1]);

            int status = 0;
            if (waitpid(pid, &status, 0) < 0) {
                perror("waitpid");
                return 2;
            }
            clock_gettime(CLOCK_MONOTONIC, &t1);

            if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
                if (fd_a >= 0) close(fd_a);
                if (fd_b >= 0) close(fd_b);
                return 4; /* target program exited with error */
            }

            if (is_cpi) {
                uint64_t va = 0, vb = 0;
                if (read(fd_a, &va, sizeof(uint64_t)) != sizeof(uint64_t) ||
                    read(fd_b, &vb, sizeof(uint64_t)) != sizeof(uint64_t)) {
                    close(fd_a);
                    close(fd_b);
                    return 3;
                }
                close(fd_a);
                close(fd_b);
                sum_a += va;
                sum_b += vb;
            } else if (is_time) {
                double dt = (double)(t1.tv_sec - t0.tv_sec) +
                            (double)(t1.tv_nsec - t0.tv_nsec) * 1e-9;
                sum_sec += dt;
            } else {
                uint64_t va = 0;
                if (read(fd_a, &va, sizeof(uint64_t)) != sizeof(uint64_t)) {
                    close(fd_a);
                    return 3;
                }
                close(fd_a);
                sum_a += va;
            }
        }

        if (is_cpi) {
            double cpi = (sum_b > 0) ? ((double)sum_a / (double)sum_b) : 0.0;
            printf("%.12f\n", cpi);
        } else if (is_time) {
            printf("%.12f\n", sum_sec);
        } else {
            printf("%lu\n", (unsigned long)sum_a);
        }
    }

    close(devnull);
    return 0;
}
"""


def parse_version_tuple(ver_str: str) -> Tuple[int, ...]:
    nums = [int(x) for x in re.findall(r"\d+", ver_str)]
    return tuple(nums) if nums else (0,)


def extract_compiler_version(bin_path: str) -> Optional[str]:
    for flags in (["-dumpfullversion", "-dumpversion"], ["-dumpversion"]):
        try:
            p = subprocess.run(
                [bin_path] + flags,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                timeout=5,
            )
            if p.returncode == 0:
                out = p.stdout.strip().splitlines()
                if out and re.search(r"\d", out[0]):
                    m = re.search(r"\d+(?:\.\d+)*", out[0])
                    if m:
                        return m.group(0)
        except OSError:
            return None
        except subprocess.SubprocessError:
            pass

    try:
        p = subprocess.run(
            [bin_path, "--version"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            timeout=5,
        )
        combined = (p.stdout + "\n" + p.stderr).strip()
        m = re.search(r"(\d+\.\d+(?:\.\d+)?)", combined)
        if m:
            return m.group(1)
    except (OSError, subprocess.SubprocessError):
        return None
    return None


def discover_latest_compiler(family: str) -> Tuple[Optional[str], Optional[str]]:
    pattern = re.compile(rf"^{re.escape(family)}(?:-\d+(?:\.\d+)*)?$")
    search_dirs = os.environ.get("PATH", "").split(os.pathsep)
    home = str(Path.home())
    for extra in (f"{home}/bin", f"{home}/.local/bin", "/usr/local/bin", "/usr/bin", "/bin"):
        if extra not in search_dirs:
            search_dirs.append(extra)

    seen_realpaths = set()
    best_ver_tuple: Optional[Tuple[int, ...]] = None
    best_ver_str: Optional[str] = None
    best_bin: Optional[str] = None

    for d in search_dirs:
        if not d or not os.path.isdir(d):
            continue
        try:
            entries = sorted(os.listdir(d))
        except OSError:
            continue
        for name in entries:
            if not pattern.match(name):
                continue
            full_path = os.path.join(d, name)
            if not (os.path.isfile(full_path) and os.access(full_path, os.X_OK)):
                continue
            real = os.path.realpath(full_path)
            if real in seen_realpaths:
                continue
            seen_realpaths.add(real)

            ver_str = extract_compiler_version(full_path)
            if not ver_str:
                continue
            ver_tuple = parse_version_tuple(ver_str)
            if best_ver_tuple is None or ver_tuple > best_ver_tuple:
                best_ver_tuple = ver_tuple
                best_ver_str = ver_str
                best_bin = full_path

    return best_bin, best_ver_str


def lower_c99_for_egcs(src_text: str) -> str:
    """Lower C99/C11 declarations (duplicate typedefs, for-init decls, mixed decls) to GNU89."""
    # 1. Collect typedef names and remove forward 'typedef struct X Y;' if redefined later
    defined_struct_typedefs = set(
        re.findall(r"typedef\s+struct\s+\w+\s*\{.*?\}\s*(\w+)\s*;", src_text, flags=re.S)
    )
    all_typedefs = set(defined_struct_typedefs)
    for m in re.finditer(r"\btypedef\b[^;{]*?\b(\w+)\s*;", src_text):
        all_typedefs.add(m.group(1))

    def strip_dup_typedef(match: re.Match) -> str:
        name = match.group(1)
        return "" if name in defined_struct_typedefs else match.group(0)

    text = re.sub(
        r"^\s*typedef\s+struct\s+\w+\s+(\w+)\s*;\s*$",
        strip_dup_typedef,
        src_text,
        flags=re.M,
    )

    c_types = {
        "void", "char", "short", "int", "long", "float", "double",
        "signed", "unsigned", "bool", "_Bool", "size_t", "ssize_t", "ptrdiff_t",
        "int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t",
        "int64_t", "uint64_t", "intptr_t", "uintptr_t",
        "const", "volatile", "register", "static", "struct", "union", "enum",
    } | all_typedefs

    type_alt = "|".join(sorted((re.escape(t) for t in c_types), key=len, reverse=True))

    # 2. Rewrite 'for (TYPE var = init; cond; step) stmt' -> '{ TYPE var = init; for (; cond; step) stmt }'
    for_decl_pat = re.compile(
        rf"\bfor\s*\(\s*((?:(?:{type_alt})\b[\s\*]*)+[A-Za-z_]\w*\s*=[^;]+);([^;]*);([^\)]*)\)"
    )
    while True:
        m = for_decl_pat.search(text)
        if not m:
            break
        start, end = m.span()
        init_decl, cond, step = m.group(1), m.group(2), m.group(3)
        # Find end of the controlled statement/block after ')'
        pos = end
        n = len(text)
        while pos < n and text[pos].isspace():
            pos += 1
        if pos < n and text[pos] == "{":
            depth = 1
            pos += 1
            while pos < n and depth > 0:
                if text[pos] == "{":
                    depth += 1
                elif text[pos] == "}":
                    depth -= 1
                pos += 1
        else:
            while pos < n and text[pos] != ";":
                pos += 1
            if pos < n:
                pos += 1
        body = text[end:pos]
        replacement = f"{{ {init_decl}; for (;{cond};{step}){body} }}"
        text = text[:start] + replacement + text[pos:]

    # 3. Wrap mixed declarations-after-statements inside compound '{ ... }' blocks
    decl_line_pat = re.compile(
        rf"^(?:(?:{type_alt})\b[\s\*]*)+[A-Za-z_]\w*\s*(?:=|;|\[|,)"
    )

    out_lines: List[str] = []
    # Stack per real '{' block: [seen_executable_stmt: bool, extra_open_braces: int, is_struct_or_init: bool]
    stack: List[List[int]] = []
    in_block_comment = False
    if0_depth = 0

    for raw_line in text.splitlines():
        s = raw_line.strip()

        # Track #if 0 ... #endif blocks so dead debug code does not confuse brace tracking
        if s.startswith("#"):
            if re.match(r"^#\s*if\s+0\b", s):
                if0_depth += 1
            elif if0_depth > 0 and re.match(r"^#\s*if", s):
                if0_depth += 1
            elif if0_depth > 0 and re.match(r"^#\s*endif\b", s):
                if0_depth -= 1
            out_lines.append(raw_line)
            continue

        if if0_depth > 0:
            out_lines.append(raw_line)
            continue

        # Strip comments and string literals on this line for syntax inspection
        clean_chars: List[str] = []
        i = 0
        while i < len(raw_line):
            if in_block_comment:
                end_c = raw_line.find("*/", i)
                if end_c == -1:
                    i = len(raw_line)
                else:
                    in_block_comment = False
                    i = end_c + 2
            else:
                if raw_line[i:i+2] == "/*":
                    in_block_comment = True
                    i += 2
                elif raw_line[i:i+2] == "//":
                    break
                elif raw_line[i] == '"':
                    i += 1
                    while i < len(raw_line) and raw_line[i] != '"':
                        if raw_line[i] == "\\":
                            i += 1
                        i += 1
                    i += 1
                else:
                    clean_chars.append(raw_line[i])
                    i += 1

        code = "".join(clean_chars).strip()
        if not code:
            out_lines.append(raw_line)
            continue

        # Check if line starts with closing '}' before anything else
        lead = code
        prefix_closers = ""
        while lead.startswith("}") and stack:
            _, extra_braces, _ = stack.pop()
            if extra_braces > 0:
                prefix_closers += "}" * extra_braces + " "
            lead = lead[1:].strip()

        line_to_emit = (prefix_closers + raw_line) if prefix_closers else raw_line

        if lead and stack and not stack[-1][2]:
            # Inside a function compound block
            is_label = bool(re.match(r"^[A-Za-z_]\w*\s*:(?!:)", lead)) and not lead.startswith("default:")
            if not is_label and not lead.startswith("case ") and not lead.startswith("default:"):
                is_decl = bool(decl_line_pat.match(lead)) and not lead.startswith("return")
                if is_decl:
                    if stack[-1][0]:
                        line_to_emit = "{ " + line_to_emit
                        stack[-1][1] += 1
                        stack[-1][0] = 0
                elif not lead.startswith("{"):
                    stack[-1][0] = 1

        # Update brace stack for any remaining '{' and '}' on this line
        # (excluding the leading '}'s we already popped above)
        rem = lead
        is_aggregate = bool(re.search(r"\b(?:struct|union|enum)\b[^;]*\{|=[^{;]*\{", code))
        for ch in rem:
            if ch == "{":
                if stack:
                    stack[-1][0] = 1
                stack.append([0, 0, 1 if is_aggregate else 0])
            elif ch == "}" and stack:
                _, extra_braces, _ = stack.pop()
                if extra_braces > 0:
                    idx = line_to_emit.rfind("}")
                    if idx != -1:
                        line_to_emit = line_to_emit[:idx] + ("}" * extra_braces) + line_to_emit[idx:]

        out_lines.append(line_to_emit)

    return "\n".join(out_lines) + "\n"


def detect_optimization_name(explicit_name: Optional[str], repo_dir: Path) -> str:
    if explicit_name and explicit_name.strip():
        return explicit_name.strip()
    try:
        p = subprocess.run(
            ["git", "rev-parse", "--abbrev-ref", "HEAD"],
            cwd=str(repo_dir),
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            timeout=5,
        )
        if p.returncode == 0:
            branch = p.stdout.strip()
            if branch and branch != "HEAD":
                return branch
        p2 = subprocess.run(
            ["git", "rev-parse", "--short", "HEAD"],
            cwd=str(repo_dir),
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            timeout=5,
        )
        if p2.returncode == 0 and p2.stdout.strip():
            return f"detached-{p2.stdout.strip()}"
    except (OSError, subprocess.SubprocessError):
        pass
    return "unknown"


def load_scenarios(scen_file: Path) -> List[Tuple[Optional[int], List[str]]]:
    scenarios: List[Tuple[Optional[int], List[str]]] = []
    with scen_file.open("r", encoding="utf-8") as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            if ":" in line:
                left, right = line.split(":", 1)
                exp = int(left.strip()) if left.strip() != "" else None
                args = right.strip().split()
            else:
                exp = None
                args = line.split()
            if args:
                scenarios.append((exp, args))
    return scenarios


def count_solutions_from_output(stdout_text: str) -> Optional[int]:
    m = re.search(r"(\d+)\s+solution\(s\)", stdout_text)
    if m:
        return int(m.group(1))
    # Fallback if summary line was removed: count non-empty hexagon blocks
    cleaned_lines = [
        ln for ln in stdout_text.splitlines()
        if not ln.startswith("leafs visited:")
    ]
    blocks = [b.strip() for b in "\n".join(cleaned_lines).split("\n\n") if b.strip()]
    return len(blocks)


def verify_binary_on_scenarios(
    bin_path: Path, scenarios: List[Tuple[Optional[int], List[str]]]
) -> Tuple[bool, str]:
    for expected_sols, args in scenarios:
        try:
            p = subprocess.run(
                [str(bin_path)] + args,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                timeout=30,
            )
        except subprocess.TimeoutExpired:
            return False, f"timeout on args {' '.join(args[:6])}"
        if p.returncode != 0:
            return False, f"exit code {p.returncode} on args {' '.join(args[:6])}"
        if expected_sols is not None:
            got = count_solutions_from_output(p.stdout)
            if got != expected_sols:
                return False, f"expected {expected_sols} solutions, got {got}"
    return True, "ok"


def fallback_perf_stat(
    bin_path: Path,
    scenarios: List[Tuple[Optional[int], List[str]]],
    aspect: str,
    perf_event: str,
    runs: int,
) -> Optional[List[float]]:
    samples: List[float] = []
    events = "cycles:u,instructions:u" if aspect == "cpi" else perf_event
    for _ in range(runs):
        tot_a = 0.0
        tot_b = 0.0
        for _, args in scenarios:
            p = subprocess.run(
                ["perf", "stat", "-x", ";", "-e", events, str(bin_path)] + args,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
                text=True,
            )
            if p.returncode != 0:
                return None
            vals: Dict[str, float] = {}
            for line in p.stderr.splitlines():
                parts = line.split(";")
                if len(parts) >= 3:
                    try:
                        vals[parts[2]] = float(parts[0])
                    except ValueError:
                        pass
            if aspect == "cpi":
                tot_a += vals.get("cycles:u", 0.0)
                tot_b += vals.get("instructions:u", 0.0)
            elif aspect == "time":
                tot_a += vals.get("duration_time", 0.0) * 1e-9
            else:
                # Match event with or without :u suffix
                base_ev = perf_event.split(":")[0]
                v = vals.get(perf_event, vals.get(base_ev, 0.0))
                tot_a += v
        if aspect == "cpi":
            samples.append(tot_a / tot_b if tot_b > 0 else 0.0)
        else:
            samples.append(tot_a)
    return samples


def format_stat(samples: List[float], fmt_kind: str) -> str:
    mean_val = statistics.mean(samples)
    std_val = statistics.stdev(samples) if len(samples) > 1 else 0.0
    if fmt_kind == "float6":
        return f"{mean_val:.6f} +- {std_val:.6f}"
    return f"{mean_val:.2f} +- {std_val:.2f}"


def upsert_csv_row(
    csv_path: Path,
    headers: List[str],
    opt_name: str,
    values: List[str],
) -> str:
    csv_path.parent.mkdir(parents=True, exist_ok=True)
    new_row = [opt_name] + values

    existing_rows: List[List[str]] = []
    if csv_path.exists() and csv_path.stat().st_size > 0:
        with csv_path.open("r", encoding="utf-8", newline="") as f:
            reader = csv.reader(f)
            existing_rows = [r for r in reader if r]

    action = "created"
    if not existing_rows:
        out_rows = [headers, new_row]
    else:
        data_rows = existing_rows[1:]
        replaced = False
        updated_data: List[List[str]] = []
        for row in data_rows:
            if row and row[0] == opt_name:
                if not replaced:
                    updated_data.append(new_row)
                    replaced = True
                    action = "replaced"
            else:
                updated_data.append(row)
        if not replaced:
            updated_data.append(new_row)
            action = "appended"
        out_rows = [headers] + updated_data

    fd, tmp_name = tempfile.mkstemp(
        prefix=f".{csv_path.name}.", dir=str(csv_path.parent), text=True
    )
    try:
        with os.fdopen(fd, "w", encoding="utf-8", newline="") as tf:
            writer = csv.writer(tf, lineterminator="\n")
            writer.writerows(out_rows)
        os.chmod(tmp_name, 0o644)
        os.replace(tmp_name, str(csv_path))
    except Exception:
        if os.path.exists(tmp_name):
            os.unlink(tmp_name)
        raise

    return action


def main() -> int:
    parser = argparse.ArgumentParser(description="Run aspect benchmarks and update CSVs.")
    parser.add_argument("--src", default="magichex.c", help="C source file to benchmark")
    parser.add_argument("--tests-dir", default="tests", help="Directory containing <aspect>.txt scenario files")
    parser.add_argument("--results-dir", default="results", help="Output directory for <aspect>.csv tables")
    parser.add_argument("--build-dir", default=".bench_tmp", help="Temporary build directory (cleaned on exit)")
    parser.add_argument("--opt-name", default="", help="Optimization name (defaults to current git branch)")
    parser.add_argument("--runs", type=int, default=100, help="Number of repetitions per test set (default: 100)")
    parser.add_argument("--aspects", nargs="*", default=None, help="Optional subset of aspects to run")
    parser.add_argument(
        "--reduced",
        action="store_true",
        help="Reduced evaluation mode: compile and measure only gcc -O0 (other columns set to N/A)",
    )
    parser.add_argument("--print-compilers", action="store_true", help="Print discovered compilers and exit")
    args = parser.parse_args()

    repo_dir = Path.cwd()
    src_path = (repo_dir / args.src).resolve()
    tests_dir = (repo_dir / args.tests_dir).resolve()
    results_dir = (repo_dir / args.results_dir).resolve()
    build_dir = (repo_dir / args.build_dir).resolve()

    compilers: Dict[str, Tuple[Optional[str], Optional[str]]] = {}
    for fam in COMPILER_FAMILIES:
        compilers[fam] = discover_latest_compiler(fam)

    if args.print_compilers:
        for fam in COMPILER_FAMILIES:
            b, v = compilers[fam]
            if b:
                print(f"{fam}: {b} (version {v})")
            else:
                print(f"{fam}: not installed (N/A)")
        return 0

    if not src_path.is_file():
        print(f"Error: source file not found: {src_path}", file=sys.stderr)
        return 1

    opt_name = detect_optimization_name(args.opt_name, repo_dir)
    selected_aspects = ASPECT_CONFIG
    if args.aspects:
        wanted = set(args.aspects)
        selected_aspects = [a for a in ASPECT_CONFIG if a[0] in wanted]
        if not selected_aspects:
            print(f"Error: no matching aspects in {args.aspects}", file=sys.stderr)
            return 1

    headers = ["optimization"]
    col_specs: List[Tuple[str, str, Optional[str]]] = []
    for fam in COMPILER_FAMILIES:
        bin_path, ver_str = compilers[fam]
        ver_label = ver_str if ver_str else "N/A"
        for opt_flag in OPT_LEVELS:
            headers.append(f"{fam} ({ver_label}) {opt_flag}")
            col_specs.append((fam, opt_flag, bin_path))

    active_pairs = {("gcc", "-O0")} if args.reduced else None

    print(f"=== Magic Hexagon Benchmark Workflow ===")
    print(f"Optimization name : {opt_name}")
    print(f"Evaluation mode   : {'reduced (gcc -O0 only)' if args.reduced else 'full (all compilers & -O0..-O3)'}")
    print(f"Runs per test set : {args.runs}")
    for fam in COMPILER_FAMILIES:
        if active_pairs is not None and all(f != fam for f, _ in active_pairs):
            continue
        b, v = compilers[fam]
        status = f"{b} (v{v})" if b else "not installed -> N/A"
        print(f"Compiler {fam:5s}    : {status}")

    if build_dir.exists():
        shutil.rmtree(build_dir)
    build_dir.mkdir(parents=True, exist_ok=True)

    try:
        # 1. Build the lightweight C measurement harness using any available C compiler
        host_cc = compilers["gcc"][0] or compilers["clang"][0] or shutil.which("cc")
        if not host_cc:
            print("Error: no C compiler found to build test harness.", file=sys.stderr)
            return 1
        harness_src = build_dir / "testset_runner.c"
        harness_bin = build_dir / "testset_runner"
        harness_src.write_text(HARNESS_C_SOURCE, encoding="utf-8")
        p_har = subprocess.run(
            [host_cc, "-O2", "-Wall", str(harness_src), "-o", str(harness_bin)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        if p_har.returncode != 0:
            print(f"Error building harness:\n{p_har.stderr}", file=sys.stderr)
            return 1

        # 2. Compile magichex.c across selected compilers and optimization flags
        compiled_bins: Dict[Tuple[str, str], Optional[Path]] = {}
        egcs_c89_src: Optional[Path] = None
        for fam, opt_flag, cc_bin in col_specs:
            if active_pairs is not None and (fam, opt_flag) not in active_pairs:
                compiled_bins[(fam, opt_flag)] = None
                continue
            if not cc_bin:
                compiled_bins[(fam, opt_flag)] = None
                continue
            out_bin = build_dir / f"magichex_{fam}_{opt_flag.lstrip('-')}"
            cmd = [cc_bin, "-Wall", opt_flag, str(src_path), "-o", str(out_bin)]
            p_cc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            if p_cc.returncode != 0 and fam == "egcs":
                # 1999 egcs-1.1.2 predates C99 mixed declarations / C11 duplicate typedefs
                if egcs_c89_src is None:
                    egcs_c89_src = build_dir / "magichex_egcs_gnu89.c"
                    egcs_c89_src.write_text(
                        lower_c99_for_egcs(src_path.read_text(encoding="utf-8")),
                        encoding="utf-8",
                    )
                p_cc = subprocess.run(
                    [cc_bin, "-Wall", opt_flag, str(egcs_c89_src), "-o", str(out_bin)],
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                )
            if p_cc.returncode != 0:
                print(
                    f"[WARN] Compilation failed for {fam} {opt_flag}:\n{p_cc.stderr}",
                    file=sys.stderr,
                )
                compiled_bins[(fam, opt_flag)] = None
            else:
                compiled_bins[(fam, opt_flag)] = out_bin

        # 3. Execute each aspect's dedicated test set and update results/<aspect>.csv
        for aspect, perf_ev, fmt_kind in selected_aspects:
            scen_file = tests_dir / f"{aspect}.txt"
            if not scen_file.is_file():
                print(f"Error: missing scenario file {scen_file}", file=sys.stderr)
                return 1
            scenarios = load_scenarios(scen_file)
            print(f"\n[Aspect: {aspect}] ({len(scenarios)} scenario(s) from tests/{aspect}.txt)")

            row_values: List[str] = []
            for fam, opt_flag, cc_bin in col_specs:
                if active_pairs is not None and (fam, opt_flag) not in active_pairs:
                    row_values.append("N/A")
                    continue
                if not cc_bin:
                    row_values.append("N/A")
                    continue
                target_bin = compiled_bins.get((fam, opt_flag))
                if target_bin is None:
                    row_values.append("COMPILE_ERR")
                    continue

                ok, reason = verify_binary_on_scenarios(target_bin, scenarios)
                if not ok:
                    print(f"  {fam:5s} {opt_flag}: VERIFY_FAIL ({reason})", file=sys.stderr)
                    row_values.append("VERIFY_ERR")
                    continue

                # Run 100 repetitions via zero-overhead PMU harness
                p_run = subprocess.run(
                    [str(harness_bin), str(target_bin), str(scen_file), aspect, str(args.runs)],
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                )
                samples: Optional[List[float]] = None
                if p_run.returncode == 0:
                    samples = [
                        float(ln.strip())
                        for ln in p_run.stdout.splitlines()
                        if ln.strip()
                    ]
                elif p_run.returncode == 3:
                    samples = fallback_perf_stat(
                        target_bin, scenarios, aspect, perf_ev, args.runs
                    )

                if not samples:
                    print(f"  {fam:5s} {opt_flag}: RUN_ERR", file=sys.stderr)
                    row_values.append("RUN_ERR")
                    continue

                cell_str = format_stat(samples, fmt_kind)
                row_values.append(cell_str)
                print(f"  {fam:5s} {opt_flag}: {cell_str}")

            csv_path = results_dir / f"{aspect}.csv"
            action = upsert_csv_row(csv_path, headers, opt_name, row_values)
            print(f"  -> {csv_path.relative_to(repo_dir)} ({action} row '{opt_name}')")

    finally:
        if build_dir.exists():
            shutil.rmtree(build_dir, ignore_errors=True)

    return 0


if __name__ == "__main__":
    sys.exit(main())
