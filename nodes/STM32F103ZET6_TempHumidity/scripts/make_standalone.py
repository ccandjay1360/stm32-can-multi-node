"""Install project-local build tools without changing App/Core/Drivers sources."""
from pathlib import Path
import argparse
from datetime import datetime
import json
import shutil
import subprocess
import sys
import zipfile

RUNTIME_FILES = (
    'build_eide.py', 'check_environment.ps1', 'cubemx_generate.py',
    'cubemx_sync.py', 'cubemx.ps1', 'driver_policy.py', 'keil-base.xml',
    'keil-debug-base.xml', 'keil.ps1', 'project_paths.py', 'project_view.py',
    'requirements.txt', 'sync_projects.py', 'validate_projects.py',
    'make_standalone.py',
)

BEFORE = '''from pathlib import Path
import json, sys
project = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(project / "scripts"))
from cubemx_sync import snapshot_debug
snapshot_debug(project)
(project / ".cubemx/sync-status.json").write_text(json.dumps({"status":"GENERATING"}), encoding="utf-8")
'''
AFTER = '''from pathlib import Path
import json, sys, traceback
project = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(project / "scripts"))
try:
    from cubemx_sync import sync
    sync(project)
    (project / ".cubemx/last-sync-error.log").unlink(missing_ok=True)
except Exception:
    error = traceback.format_exc()
    (project / ".cubemx/last-sync-error.log").write_text(error, encoding="utf-8")
    (project / ".cubemx/sync-status.json").write_text(json.dumps({"status":"FAILED","error":error}), encoding="utf-8")
    raise
'''


def install(project, backup=True):
    project = Path(project).resolve()
    config = json.loads((project/'project.json').read_text(encoding='utf-8'))
    source = Path(__file__).resolve().parent
    for name in RUNTIME_FILES:
        if not (source/name).is_file():
            raise FileNotFoundError(source/name)
    if backup:
        folder = project/'.migration-backups'
        folder.mkdir(exist_ok=True)
        path = folder/('before-local-scripts-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f')+'.zip')
        files = [project/'project.json']
        for directory in ['.eide', '.vscode', '.cubemx', 'scripts', 'Linker']:
            files.extend((project/directory).rglob('*'))
        files.extend((project/'MDK-ARM').glob('*.uv*'))
        with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as archive:
            for file in files:
                if file.is_file() and '__pycache__' not in file.parts:
                    archive.write(file, file.relative_to(project))
        print('Configuration backup:',path,flush=True)
    target = project/'scripts'
    target.mkdir(exist_ok=True)
    for name in RUNTIME_FILES:
        if (source/name).resolve() != (target/name).resolve():
            shutil.copy2(source/name,target/name)
    if config.get('driver_mode') == 'cubemx':
        hooks = project/'.cubemx'
        hooks.mkdir(exist_ok=True)
        (hooks/'before_generate.py').write_text(BEFORE,encoding='utf-8')
        (hooks/'after_generate.py').write_text(AFTER,encoding='utf-8')
    subprocess.run([sys.executable,str(target/'sync_projects.py')],cwd=project,check=True)
    (project/'独立工程使用说明.md').write_text('''# 独立工程使用说明

此工程自带 scripts，可单独复制到任意目录，也可修改外层文件夹名。无需复制父级 scripts。

1. 关闭原工程窗口，再复制整个工程文件夹（包括隐藏的 .eide、.vscode、.cubemx）。
2. 删除新副本的 build 后，打开工程内的 .code-workspace。
3. HAL 在本工程 .ioc 配置外设并 Generate Code，自动回调使用本地 scripts。
4. 在 App/Src、App/Inc 编写业务；运行 Keil: Rebuild 后下载调试。

在当前工程根目录可执行：

```powershell
python scripts/sync_projects.py
python scripts/build_eide.py
python scripts/validate_projects.py --images
```

修改外层文件夹名不会自动改变内部工程名、.ioc 文件名和 HEX 名称。不要单独改名这些文件；两端按 project.json 的 name 查找它们。SPL 新增应用文件仍需维护 project.json。

保持已安装的 Keil/CubeMX/Python 工具可用，HAL 回调需要 Windows py launcher。迁移电脑后修改工具安装路径，依赖安装用 py -m pip install -r scripts/requirements.txt。
''',encoding='utf-8')
    print('Standalone project ready:',project,flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project',type=Path,default=Path(__file__).resolve().parents[1])
    parser.add_argument('--no-backup',action='store_true',help='Only for preparing fresh template copies')
    args = parser.parse_args()
    install(args.project,not args.no_backup)
