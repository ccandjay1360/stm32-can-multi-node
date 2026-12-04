"""Generate EIDE and uVision build configuration from each project.json (Python 3.9+)."""
from pathlib import Path
import argparse
import json
import xml.etree.ElementTree as E
from project_view import display_groups, keil_groups, load_eide, virtual_folder, SOURCE_EXTENSIONS
from driver_policy import apply_driver_policy
from project_paths import project_manifests

ROOT = Path(__file__).resolve().parents[1]

def save_json(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')

def set_text(root, path, value):
    node = root
    for part in path.split('/'):
        child = node.find(part)
        if child is None:
            child = E.SubElement(node, part)
        node = child
    node.text = str(value)

def xml_save(path, root):
    path.parent.mkdir(parents=True, exist_ok=True)
    E.indent(root, space='  ')
    E.ElementTree(root).write(path, encoding='utf-8', xml_declaration=True)

def options():
    return {
        'version': 4, 'beforeBuildTasks': [], 'afterBuildTasks': [],
        'global': {'use-microLIB': True, 'output-debug-info': 'enable', 'big-endian': False},
        'c/cpp-compiler': {'optimization': 'level-0', 'one-elf-section-per-function': True,
                           'c99-mode': True, 'C_FLAGS': '', 'CXX_FLAGS': ''},
        'asm-compiler': {'thumb-mode': True},
        'linker': {'output-format': 'elf', '$outputTaskExcludes': ['.s19']}
    }

def generate(p, reset_debug=False, imported=False):
    c = json.loads((p/'project.json').read_text(encoding='utf-8'))
    if c.get('driver_mode') == 'cubemx' and not imported:
        from cubemx_sync import sync
        return sync(p)
    apply_driver_policy(p, c)
    save_json(p/'project.json', c)
    for file in [x for files in c['groups'].values() for x in files]:
        if not (p/file).is_file():
            raise FileNotFoundError(f'{p.name}: {file}')
    for inc in c['includes']:
        if not (p/inc).is_dir():
            raise FileNotFoundError(f'{p.name}: include {inc}')
    name, target = c['name'], c['target']
    storage = {
        'RAM': [{'tag':'IRAM', 'id':1, 'mem':{'startAddr':'0x20000000','size':c['ram_size']}, 'isChecked':'1', 'noInit':False}],
        'ROM': [{'tag':'IROM', 'id':1, 'mem':{'startAddr':'0x08000000','size':c['flash_size']}, 'isChecked':'1', 'isStartup':True}]
    }
    shown = display_groups(p, c)
    compiled = {file for files in c['groups'].values() for file in files}
    excluded = [f'<virtual_root>/{group}/{Path(file).name}'
                for group, files in shown.items() for file in files
                if Path(file).suffix.lower() in SOURCE_EXTENSIONS and file not in compiled]
    misc = load_eide(p).get('miscInfo', {}) if any((p/'.eide'/f).is_file() for f in ('eide.yml','eide.json')) else {}
    eide={
        'name':name, 'type':'ARM', 'dependenceList':[], 'srcDirs':[], 'outDir':'build',
        'deviceName':c['device'], 'packDir':None,
        'miscInfo':misc, 'virtualFolder':virtual_folder(shown),
        'targets': {target: {
            'excludeList':excluded, 'toolchain':'AC5',
            'compileConfig':{'cpuType':c['cpu'], 'floatingPointHardware':c['fpu'],
                'useCustomScatterFile':True, 'scatterFilePath':'Linker/flash.sct',
                'storageLayout':storage, 'options':'null'},
            'uploader':'STLink', 'uploadConfig':{'address':'0x08000000', 'bin':'', 'elFile':'None', 'optionBytes':'.eide/debug.st.option.bytes.ini', 'otherCmds':'', 'proType':'SWD', 'resetMode':'default', 'runAfterProgram':True, 'speed':24000},
            'uploadConfigMap':{},
            'custom_dep':{'name':'default','incList':c['includes'],'libList':[],'defineList':c['defines']},
            'builderOptions':{'AC5':options()}
        }}, 'version':'3.5'
    }
    # EIDE 3.27.2 migrates legacy JSON to the current 4.1 YAML schema.
    eide['version'] = '4.1'
    for info in eide['targets'].values():
        compiler = info['toolchain']
        compile_config = info.pop('compileConfig')
        compile_config['options'] = info.pop('builderOptions')[compiler]
        info['toolchainConfigMap'] = {compiler: compile_config}
        info['cppPreprocessAttrs'] = info.pop('custom_dep')
        info['uploadConfigMap'] = {info['uploader']: info.pop('uploadConfig')}
        info['settings'] = {}
    save_json(p/'.eide/eide.yml',eide)
    legacy=p/'.eide/eide.json'
    if legacy.is_file(): legacy.unlink()
    save_json(p/'.eide.usr.ctx.json',{'target':target})
    settings={
        'C_Cpp.default.configurationProvider':'cl.eide',
        'EIDE.ARM.INI.Path':'D:\\Keil5MDK\\UV4\\UV4.exe',
        'EIDE.ARM.ARMCC5.InstallDirectory':'D:\\Keil5MDK\\ARM\\ARMCC',
        'files.associations':{'*.h':'c','*.c':'c','*.s':'arm'},
        'files.encoding':'utf8', 'files.autoSave':'off',
        'editor.tabSize':4, 'editor.insertSpaces':True
    }
    # Preserve user preferences; only initialize once.
    if not (p/'.vscode/settings.json').exists(): save_json(p/'.vscode/settings.json',settings)
    tasks=[{'label':'EIDE: Build','type':'shell','command':'${command:eide.project.build}',
            'group':{'kind':'build','isDefault':True},'problemMatcher':[]}]
    for mode in ['Build','Rebuild','Open']:
        tasks.append({'label':f'Keil: {mode}', 'type':'process', 'command':'powershell.exe',
                      'args':['-NoProfile','-ExecutionPolicy','Bypass','-File','${workspaceFolder}/scripts/keil.ps1',
                              '-ProjectDir','${workspaceFolder}','-Mode',mode],
                      'problemMatcher':[], 'presentation':{'reveal':'always'}})
    tasks.append({'label':'Config: Sync current project','type':'process','command':'python',
                  'args':['${workspaceFolder}/scripts/sync_projects.py'],'problemMatcher':[]})
    save_json(p/'.vscode/tasks.json',{'version':'2.0.0','tasks':tasks})
    save_json(p/'.vscode/extensions.json',{'recommendations':['cl.eide','ms-vscode.cpptools']})
    save_json(p/(name+'.code-workspace'),{'folders':[{'path':'.'}], 'settings':{},
                                        'extensions':{'recommendations':['cl.eide','ms-vscode.cpptools']}})
    scatter=f'''LR_IROM1 0x08000000 {c['flash_size']} {{
  ER_IROM1 0x08000000 {c['flash_size']} {{
    *.o (RESET, +First)
    *(InRoot$$Sections)
    .ANY (+RO)
  }}
  RW_IRAM1 0x20000000 {c['ram_size']} {{
    .ANY (+RW +ZI)
  }}
}}
'''
    (p/'Linker').mkdir(exist_ok=True)
    (p/'Linker/flash.sct').write_text(scatter,encoding='utf-8')
    root=E.parse(ROOT/'scripts/keil-base.xml').getroot()
    t=root.find('Targets/Target')
    set_text(t,'TargetName',target)
    set_text(t,'pCCUsed','5060528::V5.06 update 5 (build 528)::ARMCC')
    set_text(t,'uAC6',0)
    tc='TargetOption/TargetCommonOption/'
    for k,v in {
        'Device':c['device'], 'PackID':c['pack'],
        'Cpu':f'IRAM(0x20000000-0x{0x20000000+int(c["ram_size"],16)-1:X}) IROM(0x08000000-0x{0x08000000+int(c["flash_size"],16)-1:X}) CLOCK({c["clock_hz"]}) CPUTYPE("{c["cpu"]}")'+(' FPU2' if c['fpu']=='single' else ''),
        'OutputDirectory':'..\\build\\Keil\\', 'OutputName':name,
        'ListingPath':'..\\build\\Keil\\', 'CreateHexFile':1,
        'DebugInformation':1, 'BrowseInformation':0,
        'SFDFile':f'$$Device:{c["device"]}${c["svd"].replace("/",chr(92))}',
        'AfterMake/RunUserProg1':0,'AfterMake/RunUserProg2':0,
        'AfterMake/UserProg1Name':'','AfterMake/UserProg2Name':''
    }.items(): set_text(t,tc+k,v)
    arm='TargetOption/TargetArmAds/'
    for k,v in {
        'ArmAdsMisc/AdsCpuType':'"Cortex-M3"' if c['family']=='F1' else '"Cortex-M4.fp"',
        'ArmAdsMisc/useUlib':1,
        'ArmAdsMisc/OnChipMemories/IRAM/StartAddress':'0x20000000',
        'ArmAdsMisc/OnChipMemories/IRAM/Size':c['ram_size'],
        'ArmAdsMisc/OnChipMemories/IROM/StartAddress':'0x08000000',
        'ArmAdsMisc/OnChipMemories/IROM/Size':c['flash_size'],
        'ArmAdsMisc/OnChipMemories/OCR_RVCT4/StartAddress':'0x08000000',
        'ArmAdsMisc/OnChipMemories/OCR_RVCT4/Size':c['flash_size'],
        'ArmAdsMisc/OnChipMemories/OCR_RVCT9/StartAddress':'0x20000000',
        'ArmAdsMisc/OnChipMemories/OCR_RVCT9/Size':c['ram_size'],
        'Cads/Optim':1, 'Cads/OneElfS':1, 'Cads/uC99':1,
        'Cads/VariousControls/Define':','.join(c['defines']),
        'Cads/VariousControls/IncludePath':';'.join('../'+i for i in c['includes']),
        'Aads/thumb':1, 'Aads/VariousControls/IncludePath':'',
        'LDads/umfTarg':0, 'LDads/useFile':1, 'LDads/ScatterFile':'..\\Linker\\flash.sct',
    }.items(): set_text(t,arm+k,v)
    set_text(t,'TargetOption/Utilities/Flash2','STLink\\ST-LINKIII-KEIL_SWO.dll')
    for key in ['SimDlgDllArguments','TargetDlgDllArguments']:
        set_text(t,'TargetOption/DllOption/'+key,'-pCM3' if c['family']=='F1' else '-pCM4')
    groups=E.SubElement(t,'Groups')
    for g,files in keil_groups(shown).items():
        group=E.SubElement(groups,'Group'); set_text(group,'GroupName',g)
        dest=E.SubElement(group,'Files')
        for fn in files:
            f=E.SubElement(dest,'File')
            set_text(f,'FileName',Path(fn).name)
            ext = Path(fn).suffix.lower()
            set_text(f,'FileType',2 if ext=='.s' else 1 if ext in ('.c','.cpp') else 5)
            set_text(f,'FilePath','..\\'+fn.replace('/','\\'))
            if ext in SOURCE_EXTENSIONS and fn not in compiled:
                set_text(f,'FileOption/CommonProperty/IncludeInBuild',0)
    xml_save(p/'MDK-ARM'/(name+'.uvprojx'),root)
    optfile=p/'MDK-ARM'/(name+'.uvoptx')
    if reset_debug or not optfile.exists():
        opt=E.parse(ROOT/'scripts/keil-debug-base.xml').getroot()
        o=opt.find('Target'); set_text(o,'TargetName',target)
        set_text(o,'TargetOption/CLKADS',c['clock_hz'])
        set_text(o,'TargetOption/DebugDescription/Enable',0)
        set_text(o,'TargetOption/DebugDescription/DbgClock',1000000)
        registry=o.find('TargetOption/TargetDriverDllRegistry')
        for x in list(registry): registry.remove(x)
        entry=E.SubElement(registry,'SetRegEntry')
        set_text(entry,'Number',0); set_text(entry,'Key','ST-LINKIII-KEIL_SWO')
        algorithm=Path(c['flash_algorithm']).stem
        path=f'$$Device:{c["device"]}${c["flash_algorithm"].replace("/",chr(92))}'
        # No probe serial or remembered CoreSight ID; select the actual probe in Keil once.
        set_text(entry,'Name',f'-U -O142 -O2254 -S0 -C0 -FO7 -FD20000000 -FC1000 -FN1 -FF0{algorithm} -FS08000000 -FL0{int(c["flash_size"],16):X} -FP0({path})')
        xml_save(optfile,opt)
    print('Generated',name)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reset-debug',action='store_true',help='Overwrite saved Keil probe settings')
    args=parser.parse_args()
    for manifest in project_manifests(ROOT):
        generate(manifest.parent,args.reset_debug)
