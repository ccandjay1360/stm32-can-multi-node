"""Generate a migrated HAL template with the installed CubeMX and verify its hook."""
from pathlib import Path
import argparse
import json
import subprocess
from cubemx_sync import sync

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project', type=Path, required=True)
    parser.add_argument('--cubemx', type=Path, default=Path('D:/STM32CubeMX/STM32CubeMX.exe'))
    args = parser.parse_args()
    project = args.project.resolve()
    config = json.loads((project/'project.json').read_text(encoding='utf-8'))
    if config.get('driver_mode') != 'cubemx':
        parser.error('This command requires a CubeMX-managed HAL template')
    executable = args.cubemx.resolve()
    java = executable.parent/'jre/bin/java.exe'
    for path in [java, executable, project/(config['name']+'.ioc')]:
        if not path.is_file():
            parser.error(f'Missing {path}')
    state = project/'.cubemx'
    script = state/'generate.mxscript'
    # Loading the IOC already selects its directory. Explicit "project path"
    # appends ProjectName when the folder was renamed, creating a nested project.
    # Windows-native paths also avoid CubeMX 6.17's '../C:/...' Core path quirk.
    script.write_text(f'config load "{project/(config["name"]+".ioc")}"\nproject generate\nexit\n', encoding='utf-8')
    status_file = state/'sync-status.json'
    status_file.write_text('{"status":"PENDING"}\n', encoding='utf-8')
    log = state/'generate.log'
    with log.open('wb') as stream:
        result = subprocess.run([str(java),'--add-opens','java.desktop/java.awt=ALL-UNNAMED',
                                 '--add-exports','java.desktop/sun.awt=ALL-UNNAMED',
                                 '-jar',str(executable),'-q',str(script)],cwd=executable.parent,
                                stdout=stream,stderr=subprocess.STDOUT)
    status = json.loads(status_file.read_text(encoding='utf-8'))
    if result.returncode or status.get('status') != 'PASS':
        raise RuntimeError(f'CubeMX generation or automatic sync failed; inspect {log} and {status_file}')
    sync(project)
    print('CubeMX generation and automatic EIDE/Keil sync passed:', project.name)
    print('Log:',log)
    return 0

if __name__ == '__main__':
    raise SystemExit(main())
