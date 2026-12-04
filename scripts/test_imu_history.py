"""Run the MPU6050 Flash history regression using a native C compiler."""

from pathlib import Path
import shutil
import subprocess
import tempfile


root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as directory:
    temporary = Path(directory)
    for header in ('imu_history.h', 'bsp_flash.h'):
        shutil.copyfile(root / 'App' / 'Inc' / header, temporary / header)
    (temporary / 'app.h').write_text('#include <stdint.h>\n#include <stdbool.h>\n', encoding='utf-8')
    exe = temporary / 'imu_history_test.exe'
    subprocess.run(['gcc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(temporary),
                    str(root / 'App/Src/imu_history.c'), str(root / 'scripts/imu_history_host.c'),
                    '-o', str(exe)], check=True, timeout=30)
    subprocess.run([str(exe)], check=True, timeout=10)
