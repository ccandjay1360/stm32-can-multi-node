"""Shared source inventory and EIDE configuration readers for these templates."""
from pathlib import Path
import copy
import json

SOURCE_EXTENSIONS = {'.c', '.cpp', '.s'}

def display_groups(project, config):
    """Show all selected library files; grouping names mirror physical directories."""
    result = {}
    for files in config['groups'].values():
        for file in files:
            result.setdefault(Path(file).parent.as_posix(), []).append(file)
    for directory in config.get('browse_dirs', []):
        for file in sorted((project / directory).rglob('*')):
            if file.is_file() and file.suffix.lower() in SOURCE_EXTENSIONS | {'.h', '.hpp'}:
                relative = file.relative_to(project).as_posix()
                group = result.setdefault(file.parent.relative_to(project).as_posix(), [])
                if relative not in group:
                    group.append(relative)
    return result

def keil_groups(groups):
    """uVision cannot nest groups; keep Src/Inc separate using path labels."""
    return groups

def load_eide(project):
    """Normalize EIDE 4.1 YAML and legacy 3.5 JSON to the fields our tools use."""
    path = project / '.eide/eide.yml'
    if not path.is_file():
        path = project / '.eide/eide.json'
    text = path.read_text(encoding='utf-8-sig')
    try:
        result = json.loads(text)  # JSON notation is valid YAML too.
    except json.JSONDecodeError:
        try:
            import yaml
        except ImportError as error:
            raise RuntimeError('Reading EIDE-saved YAML requires: python -m pip install PyYAML') from error
        result = yaml.safe_load(text)
    result = copy.deepcopy(result)
    for target in result['targets'].values():
        if 'toolchainConfigMap' in target:
            compiler = target['toolchain']
            target['compileConfig'] = target['toolchainConfigMap'][compiler]
            target['builderOptions'] = {compiler: target['compileConfig']['options']}
            target['custom_dep'] = target['cppPreprocessAttrs']
    return result

def virtual_folder(groups):
    """EIDE folder names cannot contain '/'; build real nested virtual folders."""
    root = {'name': '<virtual_root>', 'files': [], 'folders': []}
    for directory, files in groups.items():
        node = root
        for part in directory.split('/'):
            child = next((item for item in node['folders'] if item['name'] == part), None)
            if child is None:
                child = {'name': part, 'files': [], 'folders': []}
                node['folders'].append(child)
            node = child
        node['files'] = [{'path': file} for file in files]
    return root

def eide_files(config, project=None):
    def visit(folder, parent=''):
        path = f"{parent}/{folder['name']}" if parent else folder['name']
        for file in folder['files']:
            yield file['path'], path + '/' + Path(file['path']).name
        for child in folder['folders']:
            yield from visit(child, path)
    files = list(visit(config['virtualFolder']))
    if project is not None:
        for directory in config.get('srcDirs', []):
            for file in sorted((project/directory).rglob('*')):
                if file.is_file() and file.suffix.lower() in SOURCE_EXTENSIONS | {'.h', '.hpp'}:
                    name = file.relative_to(project).as_posix()
                    files.append((name, name))
    return files

def compiled_eide_sources(config, target, project=None):
    excluded = target['excludeList']
    return [file for file, virtual in eide_files(config, project)
            if Path(file).suffix.lower() in SOURCE_EXTENSIONS
            and not any(virtual == entry or virtual.startswith(entry + '/') for entry in excluded)]
