"""Headless AC5 build using the installed EIDE engine; normal editing uses VS Code."""
from pathlib import Path
import argparse
import copy
import json
import subprocess
import sys
from project_view import load_eide, compiled_eide_sources
from project_paths import project_manifests

ROOT=Path(__file__).resolve().parents[1]

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project',help='Project directory name; default builds all four')
    parser.add_argument('--extension',type=Path,help='Installed cl.eide extension directory')
    parser.add_argument('--toolchain',type=Path,default=Path('D:/Keil5MDK/ARM/ARMCC'))
    args=parser.parse_args()
    ext=args.extension
    if ext is None:
        matches=list((Path.home()/'.vscode/extensions').glob('cl.eide-*'))
        if not matches: parser.error('EIDE not found; pass --extension')
        ext=max(matches,key=lambda p:tuple(int(n) for n in p.name.removeprefix('cl.eide-').split('.') if n.isdigit()))
    builder=ext/'res/tools/win32/unify_builder/unify_builder.exe'
    model=ext/'res/data/models/arm.v5.model.json'
    for f in [builder,model,args.toolchain/'bin/armcc.exe']:
        if not f.is_file(): parser.error(f'Missing {f}')
    projects=project_manifests(ROOT,args.project)
    results=[]
    for manifest in projects:
        p=manifest.parent
        c=json.loads(manifest.read_text(encoding='utf-8'))
        if c.get('driver_mode') == 'cubemx':
            from cubemx_sync import sync
            sync(p)
            c=json.loads(manifest.read_text(encoding='utf-8'))
        e=load_eide(p)
        target=e['targets'][c['target']]
        opts=copy.deepcopy(target['builderOptions']['AC5'])
        opts['global']['microcontroller-cpu']=c['cpu'].lower()+('-sp' if c['fpu']=='single' else '')
        scatter=(p/target['compileConfig']['scatterFilePath']).as_posix()
        # Match EIDE CodeBuilder: list values are emitted as raw linker arguments.
        opts['linker']['link-scatter']=['"'+scatter+'"' if ' ' in scatter else scatter]
        out=p/'build'/c['target']; out.mkdir(parents=True,exist_ok=True)
        source=compiled_eide_sources(e,target,p)
        params=dict(name=c['name'],target=c['target'],toolchain='AC5',toolchainCfgFile=str(model.resolve()),
                    toolchainLocation=str(args.toolchain.resolve()),buildMode='fast|multhread',threadNum=4,
                    dumpPath=str(out),outDir=str(out),rootDir=str(p),ram=int(c['ram_size'],16),rom=int(c['flash_size'],16),
                    sourceList=[str(p/f) for f in source],incDirs=[str(p/i) for i in target['custom_dep']['incList']],
                    libDirs=[],defines=target['custom_dep']['defineList'],options=opts,env={},sysPaths=[])
        pf=out/'builder.params'; pf.write_text(json.dumps(params,indent=2),encoding='utf-8')
        run=subprocess.run([str(builder.resolve()),'-p',str(pf),'--rebuild','--no-color'],cwd=p,
                           stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        log=run.stdout.decode('utf-8',errors='replace').replace('\r\r\n','\n').replace('\r\n','\n')
        (out/'build.log').write_text(log,encoding='utf-8')
        print(log,flush=True)
        result={'project':p.name,'exit':run.returncode,'axf_exists':(out/(c['name']+'.axf')).is_file()}
        results.append(result)
        if result['exit'] or not result['axf_exists']: return 1
    return 0

if __name__=='__main__': sys.exit(main())
