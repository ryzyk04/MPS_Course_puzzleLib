#!/usr/bin/env python3
"""Compile and run PuzzleBus host tests. Requires Python 3.9+ and GCC/MinGW."""

import argparse
import gzip
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys


def execute(command, *, cwd=None, log=None):
    result = subprocess.run(
        [str(argument) for argument in command],
        cwd=cwd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
        timeout=120,
    )
    if log is not None:
        log.write_text(result.stdout, encoding="utf-8")
    return result


def write_response(path, arguments):
    # GCC response files avoid Windows' command-line length limit.
    quoted = []
    for argument in arguments:
        normalized = str(argument).replace("\\", "/")
        quoted.append('"' + normalized.replace('"', '\\"') + '"')
    path.write_text("\n".join(quoted) + "\n", encoding="utf-8")


def coverage_report(root, build, objects, gcov):
    coverage_dir = build / "coverage"
    coverage_dir.mkdir(exist_ok=True)
    # Remove only reports owned by this runner, never library sources.
    for report in coverage_dir.glob("*.gcov.json.gz"):
        report.unlink()

    for source, obj in objects:
        result = execute(
            [gcov, "--json-format", "--branch-probabilities", "-o", obj, source],
            cwd=coverage_dir,
        )
        if result.returncode != 0:
            print(result.stdout)
            raise RuntimeError("gcov failed")

    files = {}
    for report in coverage_dir.glob("*.gcov.json.gz"):
        with gzip.open(report, "rt", encoding="utf-8") as stream:
            document = json.load(stream)
        for item in document["files"]:
            source = Path(item["file"]).resolve()
            if not (source.is_relative_to(root / "src") or
                    source.is_relative_to(root / "include")):
                continue

            entry = files.setdefault(str(source.relative_to(root)), {
                "lines": {}, "functions": {},
            })
            for line in item["lines"]:
                number = str(line["line_number"])
                entry["lines"][number] = entry["lines"].get(number, 0) + line["count"]
            for function in item.get("functions", []):
                name = function.get("demangled_name", function["name"])
                entry["functions"][name] = (
                    entry["functions"].get(name, 0) + function["execution_count"]
                )

    if not files:
        raise RuntimeError("No library coverage records were produced")

    summary = {}
    total_lines = covered_lines = 0
    total_functions = covered_functions = 0

    print("\nLibrary coverage")
    for name, entry in sorted(files.items()):
        lines = entry["lines"]
        functions = entry["functions"]
        hit_lines = sum(count > 0 for count in lines.values())
        hit_functions = sum(count > 0 for count in functions.values())
        total_lines += len(lines)
        covered_lines += hit_lines
        total_functions += len(functions)
        covered_functions += hit_functions

        summary[name] = {
            "covered_lines": hit_lines,
            "total_lines": len(lines),
            "covered_functions": hit_functions,
            "total_functions": len(functions),
            "uncovered_lines": sorted(int(line) for line, count in lines.items() if not count),
            "uncovered_functions": [name for name, count in functions.items() if not count],
        }
        print(f"  {name}: lines {hit_lines}/{len(lines)}, "
              f"functions {hit_functions}/{len(functions)}")

    summary["total"] = {
        "covered_lines": covered_lines,
        "total_lines": total_lines,
        "covered_functions": covered_functions,
        "total_functions": total_functions,
    }
    output = build / "coverage-summary.json"
    output.write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"  Total lines {covered_lines}/{total_lines}, "
          f"functions {covered_functions}/{total_functions}")
    print(f"  Details: {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", default=os.environ.get("CXX", "g++"))
    parser.add_argument("--filter", default="", help="Run names containing this substring")
    parser.add_argument("--coverage", action="store_true", help="Collect GCC/gcov coverage")
    parser.add_argument("--gcov", default="gcov")
    parser.add_argument("--build-dir", type=Path)
    options = parser.parse_args()

    root = Path(__file__).resolve().parents[1]
    build = (options.build_dir or root / "build" / "host-tests").resolve()
    build.mkdir(parents=True, exist_ok=True)

    compiler = shutil.which(options.compiler)
    if compiler is None:
        parser.error(f"Compiler not found: {options.compiler}")
    gcov = shutil.which(options.gcov) if options.coverage else None
    if options.coverage and gcov is None:
        parser.error("gcov was not found. Use gcov from the same GCC installation.")

    build_checks = execute([sys.executable, root / "tests" / "test_build_config.py"])
    print(build_checks.stdout, end="")
    if build_checks.returncode:
        return build_checks.returncode

    sources = [
        root / "src" / "core" / name
        for name in ("Protocol.cpp", "Node.cpp", "Master.cpp")
    ]
    sources += [
        root / "src" / "avr" / "AvrTwi.cpp",
        root / "src" / "esp32" / "EspIdf.cpp",
    ]
    sources += sorted((root / "tests" / "host").glob("*.cpp"))

    common = [
        "-std=c++17", "-O0", "-g", "-Wall", "-Wextra", "-Werror", "-pedantic",
        "-I", root / "tests" / "host" / "stubs",
        "-I", root / "tests" / "host",
        "-I", root / "include",
    ]
    if options.coverage:
        common += ["--coverage", "-fprofile-abs-path"]

    objects = []
    for source in sources:
        obj = build / (source.stem + ".o")
        # A run starts with fresh counters, not accumulated results of past runs.
        for suffix in (".gcda", ".gcno"):
            path = obj.with_suffix(suffix)
            if path.exists():
                path.unlink()

        response = build / (source.stem + ".rsp")
        write_response(response, [*common, "-c", source, "-o", obj])
        result = execute([compiler, "@" + str(response)])
        if result.returncode:
            print(result.stdout)
            return result.returncode
        objects.append((source, obj))

    executable = build / ("puzzle_bus_tests.exe" if os.name == "nt" else "puzzle_bus_tests")
    link = [obj for _, obj in objects]
    if options.coverage:
        link += ["--coverage"]
    link += ["-o", executable]
    response = build / "link.rsp"
    write_response(response, link)

    result = execute([compiler, "@" + str(response)])
    if result.returncode:
        print(result.stdout)
        return result.returncode

    print(f"Running {len(sources)} translation units with {compiler}")
    result = execute([executable, options.filter], log=build / "test-results.txt")
    # Successful cases remain in the log. Keep console output readable.
    lines = result.stdout.splitlines()
    for index, line in enumerate(lines):
        if line.startswith("[FAIL]"):
            print(line)
            if index + 1 < len(lines):
                print(lines[index + 1])
    for line in lines:
        if line.startswith("Passed ") or line.startswith("No tests"):
            print(line)
    if result.returncode and not any(line.startswith("[FAIL]") for line in lines):
        print(result.stdout)

    if options.coverage:
        coverage_report(root, build, objects, gcov)

    print(f"Full log: {build / 'test-results.txt'}")
    return result.returncode


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
        print(f"Test infrastructure error: {error}", file=sys.stderr)
        raise SystemExit(2)
