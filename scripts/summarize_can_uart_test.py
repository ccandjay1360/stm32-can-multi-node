"""Summarize observed CAN transaction UART results without inferring latency.

python scripts/summarize_can_uart_test.py output/resume-tests/T1-run-current-firmware-20261117

The first result is excluded to avoid a transaction straddling capture start.
No MCU cumulative counters are available: this is a UART observation report.
"""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re


EVENT = re.compile(
    r"cmd cmd = (?P<cmd>[0-9a-fA-F]+) seq = (?P<cmd_seq>\d+) value = [0-9a-fA-F]+"
    r"|txn seq=(?P<seq>\d+) target=(?P<target>\d+) attempts=(?P<attempts>\d+) result=(?P<result>\d+)(?=\r?$)",
    re.MULTILINE,
)
MEMORY = re.compile(
    r"memory heap=(\d+) min=(\d+) UI_stack_free=(\d+) LVGL_free=(\d+)"
)
RESULT_NAMES = {2: "success", 3: "rejected", 4: "unconfirmed", 5: "submit_failed"}


def summarize(raw, capture, target=1000, skip=1):
    text = raw.decode("utf-8", errors="replace")
    commands = {}
    records = []
    for match in EVENT.finditer(text):
        if match["cmd"] is not None:
            commands[int(match["cmd_seq"])] = int(match["cmd"], 16)
        else:
            seq = int(match["seq"])
            records.append({"seq": seq, "target": int(match["target"]),
                            "attempts": int(match["attempts"]),
                            "result": int(match["result"]),
                            "command": commands.pop(seq, None)})
    selected = records[skip:skip + target]
    outcomes = Counter(RESULT_NAMES.get(row["result"], "unknown") for row in selected)
    discontinuities = [
        {"previous": previous["seq"], "next": current["seq"]}
        for previous, current in zip(selected, selected[1:])
        if (current["seq"] - previous["seq"]) % 65536 != 1
    ]
    memory = [tuple(map(int, match.groups())) for match in MEMORY.finditer(text)]
    resets = len(re.findall(r"reset caude:", text))
    complete = len(selected) == target
    fully_matched = all(row["command"] == 0xF2 for row in selected)
    capture_hash_matches = capture.get("uart_sha256") == hashlib.sha256(raw).hexdigest()
    issues = []
    if not complete:
        issues.append("Fewer than the requested observed results")
    if not fully_matched:
        issues.append("Some results have no matching received temperature-read command log")
    if discontinuities:
        issues.append("Result sequence is discontinuous or repeated")
    if resets:
        issues.append("Reset banner observed; capture may span firmware sessions")
    if not capture_hash_matches:
        issues.append("Capture file hash is missing or differs")
    if capture.get("stop_reason") != "transaction_target_reached":
        issues.append("Capture did not finish by reaching its result target")
    successes = outcomes["success"]
    return {
        "scope": "Observed UART transaction results from existing firmware; no MCU timing or cumulative-counter proof",
        "status": "observation_complete" if complete and not issues else "needs_review",
        "target_results": target,
        "excluded_initial_results": min(skip, len(records)),
        "total_received_results": len(records),
        "selected_result_count": len(selected),
        "first_seq": selected[0]["seq"] if selected else None,
        "last_seq": selected[-1]["seq"] if selected else None,
        "outcomes": {name: outcomes[name] for name in (*RESULT_NAMES.values(), "unknown")},
        "observed_success_percent": round(100 * successes / len(selected), 6) if selected else None,
        "first_attempt_success": sum(row["result"] == 2 and row["attempts"] == 1 for row in selected),
        "retry_success": sum(row["result"] == 2 and row["attempts"] > 1 for row in selected),
        "attempts_distribution": dict(Counter(str(row["attempts"]) for row in selected)),
        "matching_temperature_commands": sum(row["command"] == 0xF2 for row in selected),
        "sequence_discontinuities": discontinuities,
        "capture_elapsed_seconds": capture.get("elapsed_seconds"),
        "capture_started_utc": capture.get("started_utc"),
        "capture_ended_utc": capture.get("ended_utc"),
        "capture_stop_reason": capture.get("stop_reason"),
        "capture_port": capture.get("port"),
        "capture_baud": capture.get("baud"),
        "history_saved_logs_entire_capture": text.count("history saved"),
        "offline_logs_entire_capture": len(re.findall(r"Online = 0\b", text)),
        "reset_banners_entire_capture": resets,
        "memory_log_count_entire_capture": len(memory),
        "memory_min_bytes_entire_capture": dict(zip(
            ("heap", "heap_min", "ui_stack_free", "lvgl_free"),
            (min(values) for values in zip(*memory)))) if memory else {},
        "latency_ms": None,
        "capture_sha256_matches": capture_hash_matches,
        "uart_sha256": hashlib.sha256(raw).hexdigest(),
        "issues": issues,
        "limitations": [
            "No MCU timestamps: mean, P95 and maximum latency are unavailable.",
            "No firmware start/end/log-drop cumulative counters: complete log delivery is not established.",
            "Sequential observed results do not prove zero CAN frame loss or all workload reliability.",
            "No reset banner is not proof of no reset; memory values cover only the printed metrics.",
            "Local source hashes do not identify the firmware actually flashed.",
        ],
        "transactions": selected,
    }


def write_report(folder, report):
    (folder / "result.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    outcomes = report["outcomes"]
    lines = ["# T1 现有固件 CAN 事务观察报告", "",
             f"- 状态：{report['status']}。", 
             f"- 采集：{report['capture_port']} / {report['capture_baud']}，约 {report['capture_elapsed_seconds']} 秒。",
             f"- 排除采集起点的 {report['excluded_initial_results']} 笔结果，随后分析 {report['selected_result_count']} 笔。",
             f"- 序号：{report['first_seq']}～{report['last_seq']}；序号异常 {len(report['sequence_discontinuities'])} 处。",
             f"- 成功 {outcomes['success']}，拒绝 {outcomes['rejected']}，未确认 {outcomes['unconfirmed']}，提交失败 {outcomes['submit_failed']}，未知 {outcomes['unknown']}。",
             f"- 首次提交成功 {report['first_attempt_success']}，重试后成功 {report['retry_success']}。",
             f"- 可匹配温湿度读取命令日志：{report['matching_temperature_commands']} 笔。",
             f"- 全段历史保存日志 {report['history_saved_logs_entire_capture']} 条，OFFLINE 日志 {report['offline_logs_entire_capture']} 条，复位标记 {report['reset_banners_entire_capture']} 条。",
             f"- 全段内存日志最低值（B）：{report['memory_min_bytes_entire_capture']}。", "",
             "本结果来自串口实际收到的事务日志。当前固件无 MCU 计时与完整累计计数，因此不能报告响应延迟、证明零漏报或零丢帧；这是测试 1 的事务结果观察部分。", "",
             "原始日志、采集配置、源码指纹及结果 SHA-256 随报告保存。结果失败不删除，完整逐笔记录见 result.json。"]
    if report["issues"]:
        lines.extend(["", "需复核事项：", "", *("- " + issue for issue in report["issues"])])
    (folder / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--count", type=int, default=1000)
    parser.add_argument("--skip", type=int, default=1)
    args = parser.parse_args()
    if args.count <= 0 or args.skip < 0:
        parser.error("--count must be positive and --skip must not be negative")
    raw = (args.folder / "uart.log").read_bytes()
    capture = json.loads((args.folder / "capture.json").read_text(encoding="utf-8"))
    report = summarize(raw, capture, args.count, args.skip)
    write_report(args.folder, report)
    print(json.dumps({key: value for key, value in report.items() if key != "transactions"}, ensure_ascii=False, indent=2))
    return 0 if report["status"] == "observation_complete" else 1


if __name__ == "__main__":
    raise SystemExit(main())
