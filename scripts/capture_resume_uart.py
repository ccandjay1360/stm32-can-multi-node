"""Save UART bytes and capture metadata; never transmit application data.

python scripts/capture_resume_uart.py --list
python scripts/capture_resume_uart.py --port COMx --seconds 3300 --out output/resume-tests/T1-run1

Requires pyserial. Host receipt time is not MCU transaction latency.
"""

import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import sys
import time


ROOT = Path(__file__).resolve().parents[1]


def source_hashes():
    hashes = {}
    projects = [("F407", ROOT), ("F103", ROOT / "nodes" / "STM32F103ZET6_TempHumidity")]
    for name, project in projects:
        for directory in ("App", "Core"):
            for path in sorted((project / directory).rglob("*")):
                if path.is_file() and path.suffix.lower() in (".c", ".h"):
                    key = name + "/" + path.relative_to(project).as_posix()
                    hashes[key] = hashlib.sha256(path.read_bytes()).hexdigest()
    return hashes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list", action="store_true", help="List available serial ports")
    parser.add_argument("--port")
    parser.add_argument("--seconds", type=int, default=3300)
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--transaction-results", type=int,
                        help="Stop after this many received txn result messages")
    args = parser.parse_args()
    if args.seconds <= 0 or args.baud <= 0:
        parser.error("--seconds and --baud must be positive")
    if args.transaction_results is not None and args.transaction_results <= 0:
        parser.error("--transaction-results must be positive")

    try:
        import serial
        from serial.tools import list_ports
    except ImportError:
        parser.error("pyserial required: python -m pip install pyserial")
    if args.list:
        ports = list(list_ports.comports())
        for port in ports:
            print(f"{port.device}: {port.description}")
        if not ports:
            print("No serial ports found.")
        return 0
    if not args.port or args.out is None:
        parser.error("--port and --out are required for capture")

    output = args.out.resolve()
    output.mkdir(parents=True, exist_ok=False)
    metadata = {
        "scope": "Raw UART capture; not transaction timing or a test pass verdict",
        "port": args.port,
        "baud": args.baud,
        "format": "8N1, no flow control, DTR/RTS initially low",
        "requested_seconds": args.seconds,
        "target_received_transaction_results": args.transaction_results,
        "sources_sha256_at_capture_start": source_hashes(),
        "source_identity_note": "Local source hashes do not prove which HEX was flashed",
        "started_utc": datetime.now(timezone.utc).isoformat(),
        "bytes_received": 0,
        "stop_reason": "not_started",
    }
    meta_path = output / "capture.json"
    meta_path.write_text(json.dumps(metadata, indent=2), encoding="utf-8")
    uart = serial.Serial(port=None, baudrate=args.baud, timeout=0.2,
                         xonxoff=False, rtscts=False, dsrdtr=False)
    uart.dtr = False
    uart.rts = False
    uart.port = args.port
    started = None
    exit_code = 0
    received_results = 0
    pending = b""
    last_progress = 0
    result_pattern = re.compile(
        rb"txn seq=\d+ target=\d+ attempts=\d+ result=\d+(?=\r?$)"
    )
    try:
        uart.open()
        started = time.monotonic()
        metadata["started_utc"] = datetime.now(timezone.utc).isoformat()
        print(f"Capturing {args.port} to {output / 'uart.log'}; Ctrl+C stops capture.")
        with (output / "uart.log").open("wb") as stream:
            while time.monotonic() - started < args.seconds:
                data = uart.read(min(max(uart.in_waiting, 1), 4096))
                if data:
                    stream.write(data)
                    stream.flush()
                    metadata["bytes_received"] += len(data)
                    pending += data
                    while b"\n" in pending:
                        line, pending = pending.split(b"\n", 1)
                        received_results += len(result_pattern.findall(line))
                elapsed = time.monotonic() - started
                if elapsed - last_progress >= 30:
                    progress = {"elapsed_seconds": round(elapsed, 3),
                                "bytes_received": metadata["bytes_received"],
                                "received_transaction_results": received_results}
                    (output / "progress.json").write_text(
                        json.dumps(progress, indent=2), encoding="utf-8")
                    print(f"Progress: {received_results} received txn results, {elapsed:.0f}s")
                    last_progress = elapsed
                if args.transaction_results and received_results >= args.transaction_results:
                    metadata["stop_reason"] = "transaction_target_reached"
                    break
            else:
                metadata["stop_reason"] = "duration_reached"
    except KeyboardInterrupt:
        metadata["stop_reason"] = "user_stopped"
    except (serial.SerialException, OSError) as error:
        metadata["stop_reason"] = "capture_error"
        metadata["error"] = str(error)
        print(str(error), file=sys.stderr)
        exit_code = 1
    finally:
        uart.close()
        metadata["elapsed_seconds"] = (
            round(time.monotonic() - started, 3) if started is not None else 0
        )
        metadata["ended_utc"] = datetime.now(timezone.utc).isoformat()
        metadata["received_transaction_results"] = received_results
        raw_path = output / "uart.log"
        if raw_path.exists():
            metadata["uart_sha256"] = hashlib.sha256(raw_path.read_bytes()).hexdigest()
        if metadata["bytes_received"] == 0 and exit_code == 0:
            metadata["stop_reason"] = "no_data"
            exit_code = 1
        meta_path.write_text(json.dumps(metadata, indent=2), encoding="utf-8")
    print(f"Saved {metadata['bytes_received']} bytes; metadata: {meta_path}")
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
