"""Find local standalone projects or the direct projects in a template bundle."""
from pathlib import Path


def project_manifests(root, selected=None):
    root = Path(root).resolve()
    if selected:
        path = Path(selected).expanduser()
        candidates = [path] if path.is_absolute() else [root/path, Path.cwd()/path]
        for candidate in candidates:
            manifest = candidate if candidate.name == 'project.json' else candidate/'project.json'
            if manifest.is_file():
                return [manifest.resolve()]
        raise FileNotFoundError(f'Project not found: {selected}')
    local = root/'project.json'
    manifests = [local] if local.is_file() else sorted(root.glob('*/project.json'))
    if not manifests:
        raise FileNotFoundError(f'No project.json in {root} or its direct subdirectories')
    return manifests
