"""One serial external build and integrity check of the world pipeline, no execution."""
import json
import os
import subprocess as sp
import sys
from pathlib import Path
import build_adapter_shaders as build
import stage_world_batch as stage


def main():
    os.chdir(stage.ROOT)
    sp.run([sys.executable,'-B','-X','utf8','tools/build_rtxpt_bridge.py','--memory-limit-gb','10'],check=True)
    plan=build.build_adapter_shaders(jobs=1,check_paths=True)
    src=stage.ROOT/'renderer-rtxpt-adapter/src/main/cpp'
    includes=[src,*[stage.ROOT/build.DEFAULT_SDK_ROOT/i for i in build.SDK_INCLUDE_DIRECTORIES]]
    targets=[p for p in plan['Builds'] if 'World' in p['Shader'] or p['Shader'].startswith(('RtrTrial','RtrAuditFlux'))]
    targets.sort(key=lambda p:p['Shader'] not in stage.PAGES)
    checks={}
    for i,p in enumerate(targets,1):
        key=p['Shader'];print(f'WORLD_BUILD {i}/{len(targets)} {key}',flush=True)
        build.build_adapter_shaders(shader_name=key,jobs=1,memory_limit_gb=10)
        sig=json.loads(Path(p['Signature']).read_text('utf8'))
        actual=build._shader_input_digest(p,src,includes,Path(plan['Dxc']),Path(plan['ShaderMake']),Path(plan['Manifest']))
        stage.require(sig['Input']==actual and sig['Output']==stage.sha(Path(p['Binary'])),key)
        checks[key]=sig
    stage.stage()
    (stage.BUILD/'v5-world-pages/verified.json').write_text(json.dumps(checks,indent=2),'utf8')
    print('WORLD_BUILD verified',len(checks),'upstream unchanged',flush=True)


if __name__=='__main__':main()
