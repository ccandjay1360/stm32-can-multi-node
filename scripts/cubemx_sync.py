"""Import CubeMX's source selection, then apply this package's AC5 build profile.

Invoked by CubeMX's Python user action and by the build wrappers. App sources are
discovered automatically; Core, HAL drivers and middleware follow CubeMX's MDK
project. A local LVGL copy is registered separately because CubeMX does not manage
it. No source files or HAL module configuration are rewritten by this tool.
"""
from pathlib import Path
import argparse
import json
import re
import shutil
import xml.etree.ElementTree as E
from project_view import SOURCE_EXTENSIONS

LVGL_ROOT = 'Middlewares/Third_Party/LVGL'
# Cortex-M4 uses the software C renderer. Exclude other CPUs' SIMD backends;
# GCC-style .S files are also excluded by scanning only *.c below (AC5 build).
LVGL_EXCLUDE_DIRS = (
    'draw/sw/blend/riscv_v/',
    'draw/sw/blend/neon/',
    'draw/convert/neon/',
    'draw/convert/helium/',
)

def snapshot_debug(project):
    project = Path(project).resolve()
    config = json.loads((project/'project.json').read_text(encoding='utf-8'))
    option = project/'MDK-ARM'/(config['name']+'.uvoptx')
    if option.is_file():
        # CubeMX may replace uvoptx: preserve the user's probe and flash options.
        dest = project/'.cubemx/debug-settings.uvoptx'
        dest.parent.mkdir(exist_ok=True)
        shutil.copy2(option, dest)

def sync(project):
    from sync_projects import generate, save_json
    project = Path(project).resolve()
    c = json.loads((project/'project.json').read_text(encoding='utf-8'))
    if c.get('driver_mode') != 'cubemx':
        raise ValueError(f'{project}: not a CubeMX-managed template')
    source = project/'MDK-ARM'/(c['name']+'.uvprojx')
    tree = E.parse(source)
    targets = tree.getroot().findall('Targets/Target')
    if len(targets) != 1:
        raise ValueError('CubeMX sync supports the single-target template profile only')
    t = targets[0]
    common = t.find('TargetOption/TargetCommonOption')
    # Check the exact silicon before keeping the template's memory layout.
    device = common.findtext('Device', '')
    if not device.startswith(c['chip'][:-2]):
        raise ValueError(f'CubeMX device {device} does not match {c["chip"]}')
    includes = t.findtext('TargetOption/TargetArmAds/Cads/VariousControls/IncludePath', '')
    defines = t.findtext('TargetOption/TargetArmAds/Cads/VariousControls/Define', '')
    def relative(value):
        value = value.strip().strip('"').replace('\\','/')
        # CubeMX 6.17 CLI sometimes prefixes a drive-qualified path with '../'.
        value = re.sub(r'^(?:\.\./)+(?=[A-Za-z]:/)', '', value)
        path = (source.parent/value).resolve()
        return path.relative_to(project).as_posix()
    user_source_dirs = list(dict.fromkeys(['App/Src'] + c.get('user_source_dirs', [])))
    groups = {}
    original_groups = t.findall('Groups/Group')
    fresh_generation = any(g.findtext('GroupName','').startswith('Application/') or
                           g.findtext('GroupName','') == 'Drivers/CMSIS' for g in original_groups)
    for group in original_groups:
        if group.findtext('GroupOption/CommonProperty/IncludeInBuild','1') == '0':
            continue
        for file in group.findall('Files/File'):
            if file.findtext('FileOption/CommonProperty/IncludeInBuild','1') == '0':
                continue
            file_path = file.findtext('FilePath')
            if not file_path and not file.findtext('FileName'):
                continue  # CubeMX 6.17 emits an option-only placeholder File.
            if not file_path:
                raise ValueError('Named Keil file has no FilePath')
            name = relative(file_path)
            if (fresh_generation and group.findtext('GroupName') in c['groups']
                    and Path(name).suffix.lower() != '.s'):
                continue  # CubeMX retained our old display groups; import its fresh groups.
            if (Path(name).parts[0] == 'App' or
                    any(Path(name).is_relative_to(directory) for directory in user_source_dirs)):
                continue  # Refresh from disk below, including removal/rename.
            if name.startswith(LVGL_ROOT + '/'):
                continue  # Refresh LVGL from disk below; do not retain stale entries.
            if Path(name).suffix.lower() not in SOURCE_EXTENSIONS:
                if Path(name).suffix.lower() in ('.lib','.o','.a'):
                    raise ValueError('Binary library inputs need an explicit shared link-profile extension')
                continue
            if not (project/name).is_file():
                raise FileNotFoundError(project/name)
            files = groups.setdefault(Path(name).parent.as_posix(), [])
            if name not in files:
                files.append(name)
    for directory in user_source_dirs:
        source_dir = project/directory
        if not source_dir.is_dir():
            raise FileNotFoundError(source_dir)
        for file in sorted(source_dir.rglob('*')):
            if file.is_file() and file.suffix.lower() in SOURCE_EXTENSIONS:
                name = file.relative_to(project).as_posix()
                files = groups.setdefault(file.parent.relative_to(project).as_posix(), [])
                if name not in files:
                    files.append(name)

    library_includes = []
    library_defines = []
    lvgl = project/LVGL_ROOT
    if lvgl.is_dir():
        for required in ('lvgl.h', 'lv_conf.h', 'src/lv_init.c'):
            if not (lvgl/required).is_file():
                raise FileNotFoundError(lvgl/required)
        for file in sorted((lvgl/'src').rglob('*.c')):
            local = file.relative_to(lvgl/'src').as_posix()
            if any(local.startswith(folder) for folder in LVGL_EXCLUDE_DIRS):
                continue
            name = file.relative_to(project).as_posix()
            groups.setdefault(file.parent.relative_to(project).as_posix(), []).append(name)
        library_includes = [LVGL_ROOT, LVGL_ROOT + '/src']
        library_defines = ['LV_CONF_INCLUDE_SIMPLE']

    c['groups'] = groups
    c['includes'] = list(dict.fromkeys(
        [relative(i) for i in includes.split(';') if i.strip()] + ['App/Inc'] +
        c.get('user_includes', []) + library_includes))
    c['defines'] = list(dict.fromkeys(
        [value.strip() for value in re.split('[,;]', defines) if value.strip()] + library_defines))
    c['browse_dirs'] = list(dict.fromkeys(['App/Inc','App/Src','Core/Inc','Core/Src'] + c['includes'] +
        c.get('user_source_dirs', []) +
        [path.relative_to(project).as_posix() for path in (project/'Drivers').glob('*HAL_Driver/Src')]))
    # The .ioc stays portable: hooks are relative to its project directory.
    ioc = project/(c['name']+'.ioc')
    text = ioc.read_text(encoding='utf-8')
    clock = re.search(r'^RCC\.SYSCLKFreq_VALUE=(\d+)', text, re.M)
    if clock:
        c['clock_hz'] = int(clock.group(1))
    save_json(project/'project.json', c)
    saved = project/'.cubemx/debug-settings.uvoptx'
    if fresh_generation and saved.is_file():
        shutil.copy2(saved, project/'MDK-ARM'/(c['name']+'.uvoptx'))
    generate(project, imported=True)
    # Native EIDE watches App for new user C files; keep Core/vendor selection
    # from CubeMX. Avoid showing or compiling App twice through virtual folders.
    eide_path = project/'.eide/eide.yml'
    eide = json.loads(eide_path.read_text(encoding='utf-8'))
    eide['srcDirs'] = ['App']
    eide['virtualFolder']['folders'] = [folder for folder in eide['virtualFolder']['folders'] if folder['name'] != 'App']
    save_json(eide_path, eide)
    task_path = project/'.vscode/tasks.json'
    tasks = json.loads(task_path.read_text(encoding='utf-8'))
    for mode, label in [('Open','CubeMX: Open configuration'),('Generate','CubeMX: Generate + Sync')]:
        tasks['tasks'].append({'label':label,'type':'process','command':'powershell.exe',
            'args':['-NoProfile','-ExecutionPolicy','Bypass','-File','${workspaceFolder}/scripts/cubemx.ps1',
                    '-ProjectDir','${workspaceFolder}','-Mode',mode], 'problemMatcher':[]})
    tasks['tasks'].append({'label':'CubeMX: Sync current project','type':'process','command':'python',
        'args':['${workspaceFolder}/scripts/cubemx_sync.py','--project','${workspaceFolder}'],'problemMatcher':[]})
    save_json(task_path, tasks)
    # Snapshot again so a later generation starts with the current debug state.
    snapshot_debug(project)
    report = {'status':'PASS','project':c['name'],'sources':sum(map(len,groups.values())),
              'defines':c['defines'],'includes':c['includes']}
    save_json(project/'.cubemx/sync-status.json', report)
    (project/'.cubemx/last-sync-error.log').unlink(missing_ok=True)
    print('CubeMX -> Keil/EIDE sync:',c['name'],report['sources'],'sources')

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project', type=Path, required=True)
    parser.add_argument('--before', action='store_true')
    args = parser.parse_args()
    (snapshot_debug if args.before else sync)(args.project)
