"""Offline single-variable shader packages. Never edits retail or SDK inputs."""
import argparse, collections, json, re, shutil, struct, subprocess
from pathlib import Path
import build_adapter_shaders as s

ROOT=s.REPO_ROOT
SOURCE=ROOT/'renderer-rtxpt-adapter/src/main/cpp'
SDK=ROOT/s.DEFAULT_SDK_ROOT
OUT=ROOT/'build/v5-ledger30'
MC=ROOT.parents[1]/'Lumina-Engine'
V=MC/'build/v5'
LIVE=ROOT/'build/v5-prepared'
SUB=Path('bin/AdapterShaders')/s.PROCESSING_PASSES
CASES={'no_search':'L','scan_only':'L','skip_pair':'L','no_retain':'S','baseline':'S',
       'keep_children':'LS','unsplit':'LS','rewalk':'LS'}
sha=s._file_digest

def require(ok,why):
    if not ok:raise RuntimeError(why)

def read(p):return json.loads(p.read_text('utf8'))
def save(p,x):
    tmp=p.with_suffix('.pending');tmp.write_text(json.dumps(x,indent=2,ensure_ascii=False,sort_keys=True)+'\n','utf8');tmp.replace(p)

def parts(blob):
    data=blob.read_bytes();pos=4;out={}
    if data[:4]==b'DXBC':
        require(struct.unpack_from('<I',data,24)[0]==len(data),blob);return {'single':data}
    require(data[:4]==b'NVSP',blob)
    while pos<len(data):
        n,m=struct.unpack_from('<II',data,pos);pos+=8
        key=data[pos:pos+n].decode('ascii');pos+=n;code=data[pos:pos+m];pos+=m
        require(key not in out and code[:4]==b'DXBC' and len(code)==m==struct.unpack_from('<I',code,24)[0],blob)
        out[key]=code
    require(pos==len(data) and set(out)=={'RTR_OPTICAL_SINGLE_CHANNEL_GROUP='+str(x) for x in (0,1)},blob)
    return out

def disassemble(file,dxc,label):
    # Count static DXIL sites, not native instructions, register count or stalls.
    dest=OUT/'static'/label;dest.mkdir(exist_ok=True,parents=True);result={}
    for tag,code in parts(file).items():
        p=dest/(file.stem+'-'+tag[-1]+'.dxil');p.write_bytes(code)
        r=subprocess.run([dxc,'-dumpbin',p],stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=90,check=True)
        lines=r.stdout.decode('utf8','replace').splitlines();counts=collections.Counter();calls=collections.Counter()
        for line in lines:
            match=re.match(r'^  (?:[%@][^ ]+ = )?([a-z]+)\b',line)
            if match:counts[match[1]]+=1
            op=re.search(r'\bcall\b.*?@dx\.op\.([A-Za-z0-9_]+)',line)
            if op:calls[op[1]]+=1
        require(counts['ret'] and calls,(p,'invalid DXIL disassembly'))
        result[tag]=dict(bytes=len(code),sha256=sha(p),staticIR=sum(counts.values()),opcodes=dict(counts),dxOps=dict(calls))
    return result

def digest(plan,setup):
    return s._shader_input_digest(plan,SOURCE,[SOURCE,*[SDK/x for x in s.SDK_INCLUDE_DIRECTORIES]],
        Path(setup['Dxc']),Path(setup['ShaderMake']),Path(setup['Manifest']))

def variant(case,plan,setup,verify_only=False):
    folder=OUT/'cases'/case;folder.mkdir(parents=True,exist_ok=True)
    name=plan['Shader'];dst=folder/SUB/(name+'.bin');cfg=folder/(name+'.cfg');sig=folder/(name+'.json')
    args=list(plan['Arguments']);args[1]=str(cfg);args[args.index('--out')+1]=str(folder/'bin/AdapterShaders')
    args.extend(['-D','RTR_DIAG_'+case.upper()+'=1'])
    spec=dict(plan,Arguments=args);fingerprint=digest(spec,setup)
    if not (sig.is_file() and dst.is_file() and read(sig)==dict(Input=fingerprint,Output=sha(dst))):
        require(not verify_only,(case,name,'stale input or output'))
        cfg.write_text(plan['Content']+'// Ledger input '+fingerprint+'\n','utf8')
        require(not s.run_bounded(Path(setup['ShaderMake']),args,working_directory=SOURCE,memory_limit_gb=10),name)
        require(len(parts(dst))==2 and sha(dst)!=sha(Path(plan['Binary'])),(name,case,'unchanged trial'))
        save(sig,dict(Input=fingerprint,Output=sha(dst)))
    return dst

def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--cases',action='store_true');parser.add_argument('--stage',action='store_true');o=parser.parse_args()
    setup=s.build_adapter_shaders(jobs=1,check_paths=True);base=read(OUT/'focus-build.json');plans={p['Shader']:p for p in setup['Builds'] if p['Shader']+'.bin' in base['sha256']}
    require(len(plans)==17,'world configuration');report={};current={};total=0
    for name,p in plans.items():
        binary=Path(p['Binary']);sig=read(Path(p['Signature']));old=OUT/binary.name
        require(sig==dict(Input=digest(p,setup),Output=sha(binary)),(name,'stale shader'))
        require(sha(old)==base['sha256'][binary.name],(name,'backup changed'))
        if name not in ('RtrAuditWorldLighting','RtrAuditWorldShading'):
            require(sha(old)==sha(binary),(name,'unexpected non-audit change'))
        else:require(sha(old)!=sha(binary),'audit not rebuilt')
        total+=len(parts(binary));current[binary.name]=binary
    require(total==27,'container count');print('27 DXIL containers; non-audit blobs unchanged.',flush=True)
    if o.cases:
        for case,targets in CASES.items():
            report[case]={}
            for t in targets:
                p=plans['RtrTrialWorld'+('Lighting' if t=='L' else 'Shading')]
                file=variant(case,p,setup);report[case][file.name]=sha(file);print(case,file.name,'validated',flush=True)
        save(OUT/'cases.json',report)
    if not o.stage:return
    report=read(OUT/'cases.json');require(set(report)==set(CASES),'incomplete trials');ir={}
    for label,folder in [('receiver',LIVE/SUB),('before',ROOT/'build/v5-before-receiver-1230')]:
        ir[label]={name:disassemble(folder/(name+'.bin'),setup['Dxc'],label) for name in ('RtrWorldLighting','RtrWorldShading','RtrTrialWorldShading','RtrTrialOpaqueShading')}
    for case,files in report.items():
        ir[case]={}
        require(set(files)=={'RtrTrialWorld'+('Lighting' if t=='L' else 'Shading')+'.bin' for t in CASES[case]},'trial inventory')
        for name,hashval in files.items():
            p=variant(case,plans[Path(name).stem],setup,verify_only=True)
            require(sha(p)==hashval and len(parts(p))==2,'trial hash')
            ir[case][p.stem]=disassemble(p,setup['Dxc'],case)
    save(OUT/'dxil.json',ir)
    # Keep the previous prepared capture package byte-for-byte. Only the two
    # audit PSOs and the selected isolated trial PSOs differ in the new roots.
    expected=read(V/'x3receiverGain101/meta.json')['runtime_files']
    require({p.relative_to(LIVE).as_posix():sha(p) for p in LIVE.rglob('*') if p.is_file()}==expected,'unverified source runtime')
    require(sha(V/'locked.jar')==base['sha256']['locked.jar'],'jar mismatch')
    runtime=OUT/'runtime';shutil.copytree(LIVE,runtime,dirs_exist_ok=True)
    for name,p in current.items():
        if name.startswith('RtrAuditWorld'):shutil.copyfile(p,runtime/SUB/name)
    fixed={p.relative_to(runtime).as_posix():sha(p) for p in runtime.rglob('*') if p.is_file()}
    require(fixed.keys()==expected.keys() and sum(v!=expected[k] for k,v in fixed.items())==2,'runtime inventory')
    scripts=[V/x for x in ('capture.py','probe.py','ac.py','audit_world.py','results.py','StageTails.class','locked.jar')]+sorted((MC/'tools').glob('world_*.py'))
    s.assert_rtxpt_upstream(sdk_root=s.DEFAULT_SDK_ROOT)
    save(OUT/'ledger-build.json',dict(version=1,expected=fixed,inputs={str(x.relative_to(MC)):sha(x) for x in scripts},
        trials=report,staticReport=sha(OUT/'dxil.json'),containers=total,trialContainers=2*sum(map(len,report.values())),
        source={k:read(Path(p['Signature'])) for k,p in plans.items()}))
    print('Staged isolated ledger; original prepared runtime intact. No session launched.')
if __name__=='__main__':main()
