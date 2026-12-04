"""Test the actual history_store.c on a host PC with a simulated SPI NOR.

Run: python scripts/test_history_store.py [--cc gcc]
Requires native GCC, not arm-none-eabi-gcc. Does not access the board.
Firmware source/header copies, logs and report: build/history-tests/.
"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
CASES = [
    "uninitialized_and_invalid_arguments",
    "empty_flash",
    "wire_format_and_sector_padding",
    "latest_count_and_buffer_bounds",
    "record_sequence_above_65535",
    "multiple_wraps_and_restarts",
    "corrupt_record_skipped",
    "partial_write_then_restart",
    "write_failure_consumes_slot",
    "readback_failure_then_restart",
    "erase_failure_then_retry",
    "partial_erase_then_restart",
    "power_cut_after_erase",
    "init_read_failure_blocks_append",
    "only_invalid_records",
    "format_recovers_foreign_data",
    "format_failures_block_append",
    "query_read_failure_current_behavior",
]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="gcc")
    args = parser.parse_args()
    compiler = shutil.which(args.cc)
    if not compiler or "arm-none-eabi" in compiler.lower():
        parser.error("Native GCC required; use --cc path/to/native/gcc.exe")

    out = ROOT / "build/history-tests"
    include = out / "include"
    include.mkdir(parents=True, exist_ok=True)
    paths = [ROOT / "App/Src/history_store.c",
             ROOT / "App/Inc/history_store.h",
             ROOT / "App/Inc/bsp_flash.h",
             ROOT / "scripts/history_store_host.c"]
    hashes = {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in paths}
    # Keep the complete module and storage declarations unchanged. Stub app.h
    # and the UART logger's declaration to remove STM32/RTOS dependencies.
    shutil.copyfile(paths[0], out / "history_store_actual.c")
    shutil.copyfile(paths[1], include / "history_store.h")
    shutil.copyfile(paths[2], include / "bsp_flash.h")
    (include / "app.h").write_text(
        "#pragma once\n#include <stdint.h>\n#include <stdbool.h>\n"
        "#include <stddef.h>\n", encoding="utf-8")
    (include / "bsp_uart1.h").write_text(
        "#pragma once\n#include <stdbool.h>\n"
        "bool Printf(const char *fmt, ...);\n", encoding="utf-8")

    exe = out / "test_history_store.exe"
    command = [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
               "-I", str(include), "-I", str(out), str(paths[3]), "-o", str(exe)]
    build = subprocess.run(command, capture_output=True, text=True,
                           errors="replace", timeout=60)
    (out / "compile.log").write_text(build.stdout + build.stderr, encoding="utf-8")
    report = {
        "scope": "Actual complete history_store.c and public headers; mocked SPI NOR; "
                 "not validation of SPI/HAL timing, real power loss, or RTOS scheduling",
        "model": "4 x 4096 bytes at 0x20000; NOR 1-to-0 writes; byte-partial "
                 "program/erase faults and a cut after erase; record sequence does not wrap",
        "compiler": compiler, "compile_command": command,
        "compile_exit_code": build.returncode, "sources_sha256": hashes,
        "results": [],
    }
    if build.returncode:
        print(build.stdout + build.stderr)
    else:
        for case in CASES:
            try:
                run = subprocess.run([str(exe), case], capture_output=True,
                                     text=True, errors="replace", timeout=20)
                result = dict(name=case, exit_code=run.returncode,
                              stdout=run.stdout, stderr=run.stderr)
            except subprocess.TimeoutExpired:
                result = dict(name=case, exit_code=-1, stdout="", stderr="Timed out")
            report["results"].append(result)
            print(("PASS" if result["exit_code"] == 0 else "FAIL") + ": " + case)
            if result["exit_code"]:
                print(result["stdout"] + result["stderr"])

    report["sources_unchanged"] = all(
        hashlib.sha256(p.read_bytes()).hexdigest() == hashes[str(p.relative_to(ROOT))]
        for p in paths)
    (out / "report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2),
                                     encoding="utf-8")
    failed = build.returncode != 0 or not report["sources_unchanged"] or any(
        r["exit_code"] for r in report["results"])
    passed = sum(r["exit_code"] == 0 for r in report["results"])
    print(f"{passed}/{len(CASES)} cases passed. Report: {out / 'report.json'}")
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
