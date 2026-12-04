"""Check EIDE/Keil configuration consistency; optionally compare built HEX images."""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import xml.etree.ElementTree as E
from project_view import display_groups, keil_groups, load_eide, compiled_eide_sources, eide_files, SOURCE_EXTENSIONS
from driver_policy import HAL_MODULES, SPL_MODULES
from project_paths import project_manifests

ROOT=Path(__file__).resolve().parents[1]

def require(ok, message):
    if not ok: raise ValueError(message)

def read_hex(path):
    image={}; base=0; eof=False
    for line in path.read_text(encoding='ascii').splitlines():
        require(line.startswith(':'),f'{path}: invalid HEX record')
        b=bytes.fromhex(line[1:]); count=b[0]; kind=b[3]
        require(len(b)==count+5 and sum(b)%256==0,f'{path}: HEX checksum/length')
        addr=int.from_bytes(b[1:3],'big'); data=b[4:4+count]
        if kind==0:
            for i,v in enumerate(data):
                a=base+addr+i
                require(a not in image or image[a]==v,f'{path}: overlapping records')
                image[a]=v
        elif kind==1: eof=True
        elif kind==2: base=int.from_bytes(data,'big')<<4
        elif kind==4: base=int.from_bytes(data,'big')<<16
        elif kind not in (3,5): raise ValueError(f'{path}: unsupported HEX type {kind}')
    require(eof,f'{path}: missing EOF')
    return image

def check(p, images, pack_root):
    c=json.loads((p/'project.json').read_text(encoding='utf-8'))
    e=load_eide(p)
    t=e['targets'][c['target']]
    k=E.parse(p/'MDK-ARM'/(c['name']+'.uvprojx')).getroot().find('Targets/Target')
    groups=c['groups']; expected={str((p/f).resolve()) for fs in groups.values() for f in fs}
    shown=display_groups(p,c)
    display_expected={str((p/f).resolve()) for fs in shown.values() for f in fs}
    display_e={str((p/f).resolve()) for f,_ in eide_files(e,p)}
    keil_files=k.findall('Groups/Group/Files/File')
    display_k={str((p/'MDK-ARM'/f.findtext('FilePath').replace('\\','/')).resolve()) for f in keil_files}
    actual_e={str((p/f).resolve()) for f in compiled_eide_sources(e,t,p)}
    actual_k={str((p/'MDK-ARM'/f.findtext('FilePath').replace('\\','/')).resolve()) for f in keil_files
              if Path(f.findtext('FilePath')).suffix.lower() in SOURCE_EXTENSIONS
              and f.findtext('FileOption/CommonProperty/IncludeInBuild', '1')!='0'}
    require(display_e==display_k==display_expected,f'{p.name}: displayed library coverage differs')
    def check_folder(folder):
        require('/' not in folder['name'],f'{p.name}: EIDE folder names must be nested')
        for child in folder['folders']: check_folder(child)
    check_folder(e['virtualFolder'])
    require([g.findtext('GroupName') for g in k.findall('Groups/Group')]==list(keil_groups(shown)),f'{p.name}: Keil groups must separate physical directories')
    for f in display_expected: require(Path(f).is_file(),f'Missing {f}')
    require(actual_e==actual_k==expected,f'{p.name}: source sets differ')
    if c.get('driver_mode') == 'all_supported':
        header = (p/'App/Inc/peripherals_enabled.h').read_text(encoding='utf-8')
        modules = (HAL_MODULES if c['layer']=='HAL' else SPL_MODULES)[c['chip']]
        if c['layer']=='HAL':
            for module in modules:
                require(f'#define HAL_{module}_MODULE_ENABLED\n' in header,f'{p.name}: missing HAL module {module}')
        else:
            for module in modules:
                name = 'misc' if module=='misc' else ('stm32f10x_' if c['family']=='F1' else 'stm32f4xx_')+module
                require(f'#include "{name}.h"' in header,f'{p.name}: missing SPL module {module}')
        require(all('template' not in f and '/Legacy/' not in f for fs in groups.values() for f in fs),f'{p.name}: conflicting template or legacy source enabled')
    require(len(expected)==sum(map(len,groups.values())),f'{p.name}: duplicate source')
    for f in expected: require(Path(f).is_file(),f'Missing {f}')
    require(sum(f.lower().endswith('.s') for f in expected)==1,f'{p.name}: startup count')
    require(t['toolchain']=='AC5' and k.findtext('uAC6')=='0',f'{p.name}: compiler mismatch')
    require(t['custom_dep']['defineList']==c['defines'],f'{p.name}: EIDE defines')
    require(k.findtext('TargetOption/TargetArmAds/Cads/VariousControls/Define').split(',')==c['defines'],f'{p.name}: Keil defines')
    inc=k.findtext('TargetOption/TargetArmAds/Cads/VariousControls/IncludePath').split(';')
    require([str((p/'MDK-ARM'/s).resolve()) for s in inc]==[str((p/s).resolve()) for s in c['includes']],f'{p.name}: includes')
    require(t['custom_dep']['incList']==c['includes'],f'{p.name}: EIDE includes')
    require(k.findtext('TargetOption/TargetCommonOption/Device')==c['device'],f'{p.name}: device')
    require(t['compileConfig']['cpuType']==c['cpu'] and t['compileConfig']['floatingPointHardware']==c['fpu'],f'{p.name}: CPU/FPU')
    for tag,size in [('IRAM',c['ram_size']),('IROM',c['flash_size'])]:
        require(int(k.findtext(f'TargetOption/TargetArmAds/ArmAdsMisc/OnChipMemories/{tag}/Size'),16)==int(size,16),f'{p.name}: {tag}')
    require(k.findtext('TargetOption/TargetArmAds/LDads/ScatterFile').replace('\\','/')=='../Linker/flash.sct',f'{p.name}: Keil scatter')
    require(t['compileConfig']['scatterFilePath']=='Linker/flash.sct',f'{p.name}: EIDE scatter')
    for f in c['includes']: require((p/f).is_dir(),f'{p.name}: missing include {f}')
    opt=E.parse(p/'MDK-ARM'/(c['name']+'.uvoptx')).getroot()
    require(opt.findtext('Target/TargetOption/DebugOpt/pMon')=='STLink\\ST-LINKIII-KEIL_SWO.dll',f'{p.name}: debug driver')
    if pack_root:
        vendor,pack,version=c['pack'].split('.',2)
        d=pack_root/vendor/pack/version
        for f in [c['flash_algorithm'],c['svd']]: require((d/f).is_file(),f'{p.name}: missing pack file {d/f}')
    result={'project':p.name,'configuration':'PASS','sources':len(expected),
            'displayed_files':len(display_expected),'excluded_sources':len(t['excludeList']),
            'directory_groups':list(shown),'keil_groups':list(keil_groups(shown))}
    if images:
        a=read_hex(p/'build/Debug'/(c['name']+'.hex'))
        b=read_hex(p/'build/Keil'/(c['name']+'.hex'))
        require(a==b,f'{p.name}: EIDE and Keil flash images differ')
        require(all(0x08000000<=x<0x08000000+int(c['flash_size'],16) for x in a),f'{p.name}: flash overflow')
        vec=bytes(a[0x08000000+i] for i in range(64))
        sp,reset=struct.unpack_from('<II',vec)
        systick=struct.unpack_from('<I',vec,60)[0]
        require(0x20000000<sp<=0x20000000+int(c['ram_size'],16) and sp%8==0,f'{p.name}: initial stack')
        for n,v in [('Reset',reset),('SysTick',systick)]:
            require(v&1 and (v&~1) in a,f'{p.name}: invalid {n} vector')
        result.update(flash_image='IDENTICAL',image_sha256=hashlib.sha256(bytes(a[k] for k in sorted(a))).hexdigest(),initial_sp=f'0x{sp:08X}',reset=f'0x{reset:08X}',systick=f'0x{systick:08X}')
    return result

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--images',action='store_true',help='Require EIDE and Keil build outputs; compare flash content')
    parser.add_argument('--pack-root',type=Path,help='Optional installed pack root, e.g. D:/Keil5MDK/ARM/PACK')
    parser.add_argument('--report',type=Path)
    parser.add_argument('--project',type=Path,help='Optional project directory; local standalone project is the default')
    args=parser.parse_args()
    results=[check(f.parent,args.images,args.pack_root) for f in project_manifests(ROOT,args.project)]
    if args.report:
        args.report.parent.mkdir(parents=True,exist_ok=True)
        args.report.write_text(json.dumps(results,indent=2)+'\n',encoding='utf-8')
    for r in results: print(r['project'],r['configuration'],r.get('flash_image',''))
