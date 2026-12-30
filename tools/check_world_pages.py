"""Serial, bounded, compute-only verification. Never starts the game or profiles it."""
from pathlib import Path
import subprocess as sp
import os
import sys
from build_adapter_shaders import DEFAULT_DXC

ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'build/v5-world-pages/check'
SRC=ROOT/'renderer-rtxpt-adapter/src/main/cpp'


def main():
    os.chdir(ROOT);OUT.mkdir(exist_ok=True,parents=True)
    sp.run([sys.executable,'-B','-X','utf8','-m','unittest','discover','-s','tools','-p','test_world*.py'],check=True)
    dxil=[]
    def shader(name,file,main,*defs):
        target=OUT/(name+'.dxil')
        sp.run([ROOT/DEFAULT_DXC,'-T','cs_6_5','-HV','2021','-E',main,'-I',SRC,'-Fo',target,*['-D'+v for v in defs],ROOT/'tools'/file],check=True)
        dxil.append(target)
    for i,key in enumerate(('RTR_GRID_BATCH=1','RTR_DISPLAY_TILE=16','RTR_DISPLAY_TILE=32')):
        shader('previous'+str(i),'world_batch_fixture.hlsl','main',key)
    for x,y,c,w in ((16,16,64,128),(16,16,128,64),(32,16,128,256),(32,32,64,64),(32,32,128,64),(32,32,256,256),(64,32,128,128),(64,64,256,64)):
        for k in (-1,0,1):
            shader(f'page-{x}-{y}-{c}-{w}-{k}','world_page_fixture.hlsl','produce' if k<0 else 'consume',
                   f'PAGE_X={x}',f'PAGE_Y={y}',f'RTR_PAGE_THREADS={c}',f'WORKERS={w}',f'KIND={max(k,0)}')
    vswhere=Path(os.environ['ProgramFiles(x86)'])/'Microsoft Visual Studio/Installer/vswhere.exe'
    vs=Path(sp.check_output([vswhere,'-latest','-property','installationPath'],text=True).strip())
    env=vs/'VC/Auxiliary/Build/vcvars64.bat';exe=OUT/'fixture.exe'
    batch=OUT/'fixture.cmd'
    batch.write_text(f'@echo off\ncall "{env}" || exit /b 1\ncl /nologo /EHsc /std:c++17 /utf-8 /MP1 "{ROOT}/tools/world_batch_fixture.cpp" /Fo"{OUT}/fixture.obj" /Fe"{exe}" d3d12.lib dxgi.lib\n','utf8')
    sp.run(['cmd.exe','/d','/c',batch],check=True)
    sp.run([exe,*dxil],check=True)


if __name__=='__main__':main()
