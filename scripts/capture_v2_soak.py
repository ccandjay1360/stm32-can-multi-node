"""Capture and assess the F407 V2 UART over a timed, receive-only run."""

import argparse
from collections import Counter
from datetime import datetime
import hashlib
import json
from pathlib import Path
import re
import time

import serial


STATUS = re.compile(rb'node online: t_h=([01]) imu=([01])')
HEARTBEAT = re.compile(rb'heartbeat: can id = (101|102) state = (\d+)')
IMU = re.compile(rb'IMU seq=(\d+) A=(-?\d+),(-?\d+),(-?\d+) G=(-?\d+),(-?\d+),(-?\d+)')
ENV = re.compile(rb'new sample seq=0x([\da-fA-F]+) humi=-?\d+\.\d+% temp=-?\d+\.\d+ C')
MEMORY = re.compile(rb'memory heap=(\d+) min=(\d+) UI_stack_free=(\d+) LVGL_free=(\d+)')
RESET = re.compile(rb'reset\s+cau(?:se|de): [^\r\n]+', re.I)


def capture(port, seconds, output):
    output.mkdir(parents=True, exist_ok=False)
    counts = Counter()
    first_memory = last_memory = min_memory = None
    memory_fields = ('heap', 'min_heap', 'ui_stack_free', 'lvgl_free')
    latest = {}
    longest_gap = {}
    sequences = {}
    gap_limits = {'imu': 3.0, 'temperature_humidity': 9.0,
                  'heartbeat_101': 3.0, 'heartbeat_102': 3.0}
    # status 只在在线状态翻转时打印，不能按周期做缺口判定
    gap_exempt = {'status'}
    startup_grace = 5.0
    incidents = []
    pending = b''
    discard_first = True
    started = None
    next_progress = 0.0
    raw_path = output / 'uart.log'
    report = {'port': port, 'baud': 115200, 'requested_seconds': seconds,
              'started_at': None, 'timestamp_basis': 'Host receipt time, not MCU timing'}

    def flag(kind, elapsed, line=b''):
        counts[kind] += 1
        if len(incidents) < 30:
            incidents.append({'kind': kind, 'elapsed_seconds': round(elapsed, 3),
                              'line': line.decode('ascii', errors='replace')})

    def mark(stream, elapsed, line, sequence=None):
        counts[stream] += 1
        if stream in gap_exempt:
            return
        if stream in latest:
            gap = elapsed - latest[stream]
            longest_gap[stream] = max(longest_gap.get(stream, 0.0), gap)
            if gap > gap_limits[stream]:
                flag(f'{stream}_gap', elapsed, line)
        latest[stream] = elapsed
        if sequence is not None:
            if stream in sequences and sequence != (sequences[stream] + 1) & 0xffff:
                flag(f'{stream}_sequence_discontinuity', elapsed, line)
            sequences[stream] = sequence

    def write_progress(elapsed, status):
        progress = {'status': status, 'started_at': report['started_at'],
                    'elapsed_seconds': round(elapsed, 3), 'requested_seconds': seconds,
                    'counts': dict(counts)}
        temporary = output / 'progress.tmp'
        temporary.write_text(json.dumps(progress, indent=2), encoding='utf-8')
        temporary.replace(output / 'progress.json')

    uart = serial.Serial(port=None, baudrate=115200, timeout=0.2,
                         xonxoff=False, rtscts=False, dsrdtr=False)
    uart.dtr = uart.rts = False
    uart.port = port
    try:
        uart.open()
        started = time.monotonic()
        report['started_at'] = datetime.now().astimezone().isoformat()
        with raw_path.open('wb') as raw, (output / 'uart-timestamped.log').open('wb') as timed:
            while time.monotonic() - started < seconds:
                data = uart.read(min(max(uart.in_waiting, 1), 4096))
                elapsed = time.monotonic() - started
                if data:
                    raw.write(data)
                    raw.flush()
                    counts['bytes_received'] += len(data)
                    pending += data
                while b'\n' in pending:
                    line, pending = pending.split(b'\n', 1)
                    line = line.rstrip(b'\r')
                    stamp = datetime.now().astimezone().isoformat(timespec='milliseconds')
                    timed.write(f'{stamp} +{elapsed:.3f}s '.encode('ascii') + line + b'\n')
                    if discard_first:
                        discard_first = False
                        continue
                    if match := STATUS.fullmatch(line):
                        mark('status', elapsed, line)
                        if match.groups() != (b'1', b'1'):
                            flag('node_offline', elapsed, line)
                    elif match := HEARTBEAT.fullmatch(line):
                        mark('heartbeat_' + match[1].decode('ascii'), elapsed, line)
                        if match[2] != b'0':
                            flag('fault_heartbeat', elapsed, line)
                    elif match := IMU.fullmatch(line):
                        mark('imu', elapsed, line, int(match[1]))
                        if not any(map(int, match.groups()[1:])):
                            flag('imu_all_zero', elapsed, line)
                    elif match := ENV.fullmatch(line):
                        mark('temperature_humidity', elapsed, line, int(match[1], 16))
                    elif match := MEMORY.fullmatch(line):
                        last_memory = tuple(map(int, match.groups()))
                        first_memory = first_memory or last_memory
                        min_memory = last_memory if min_memory is None else tuple(map(min, zip(min_memory, last_memory)))
                        counts['memory_records'] += 1
                    elif RESET.search(line) and elapsed > startup_grace:
                        flag('gateway_reset', elapsed, line)
                timed.flush()
                if elapsed >= next_progress:
                    write_progress(elapsed, 'running')
                    next_progress = elapsed + 30.0
        report['stop_reason'] = 'duration_reached'
    except KeyboardInterrupt:
        report['stop_reason'] = 'interrupted'
    except (serial.SerialException, OSError) as error:
        report.update(stop_reason='capture_error', error=str(error))
    finally:
        uart.close()

    elapsed = time.monotonic() - started if started is not None else 0.0
    for stream, limit in gap_limits.items():
        gap = elapsed - latest.get(stream, 0.0)
        longest_gap[stream] = max(longest_gap.get(stream, 0.0), gap)
        if gap > limit:
            flag(f'{stream}_final_gap', elapsed)
        if stream not in latest:
            flag(f'{stream}_missing', elapsed)
    report.update(ended_at=datetime.now().astimezone().isoformat(),
                  elapsed_seconds=round(elapsed, 3), counts=dict(counts),
                  gap_threshold_seconds=gap_limits,
                  max_gap_seconds={stream: round(gap, 3) for stream, gap in longest_gap.items()},
                  memory={key: dict(zip(memory_fields, value)) if value else None for key, value in
                          (('first', first_memory), ('last', last_memory), ('min_observed', min_memory))},
                  first_incidents=incidents,
                  scope='Gateway UART observations only; not a CAN bus trace or a sensor fault-injection test')
    if raw_path.is_file():
        report['uart_sha256'] = hashlib.sha256(raw_path.read_bytes()).hexdigest()
    report['verdict'] = ('PASS' if report['stop_reason'] == 'duration_reached' and
                         elapsed >= seconds and not incidents else 'REVIEW')
    (output / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    write_progress(elapsed, report['verdict'])
    print(json.dumps(report, indent=2))
    return 0 if report['verdict'] == 'PASS' else 1


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', required=True)
    parser.add_argument('--seconds', type=int, default=5400)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error('--seconds must be positive')
    raise SystemExit(capture(args.port, args.seconds, args.out))
