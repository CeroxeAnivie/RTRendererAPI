"""Compile adapter shaders with ShaderMake and DXC outside the upstream source tree."""

import argparse
from fnmatch import fnmatchcase
import json
from pathlib import Path
import re
import subprocess
import sys

from assert_rtxpt_upstream import assert_rtxpt_upstream
from install_dxc import DEFAULT_DXC, install_dxc
from invoke_bounded_build import run_bounded


REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_SDK_ROOT = 'build/upstream-rtxpt/source'
DEFAULT_SHADER_MAKE = f'{DEFAULT_SDK_ROOT}/bin/ShaderMake.exe'
DEFAULT_RUNTIME_DIRECTORY = 'build/upstream-rtxpt/runtime/rtxpt_v.1.9.0_binaries/bin'
SDK_INCLUDE_DIRECTORIES = (
    'Rtxpt/Shaders', 'Rtxpt/ProcessingPasses', 'Rtxpt', 'External/Donut/include',
    'External/Nrd/Shaders', 'External/Rtxdi/Include', 'External',
)
PROCESSING_PASSES = 'app/ProcessingPasses'
SHADER_NAME = re.compile(r'Rtr[A-Za-z0-9]+', flags=re.IGNORECASE | re.ASCII)
MANIFEST_LINE = re.compile(r'^\s*(Rtr[A-Za-z0-9]+)\.hlsl\s+(.+)$', flags=re.IGNORECASE | re.ASCII)


def _shader_configurations(source, manifest, shader_name):
    if shader_name and not SHADER_NAME.fullmatch(shader_name):
        raise ValueError('ShaderName must be an adapter shader base name.')
    shaders = {}
    for line in manifest.read_text(encoding='utf-8-sig').splitlines():
        if not line.strip() or line.lstrip().startswith('//'):
            continue
        match = MANIFEST_LINE.fullmatch(line)
        if not match:
            raise ValueError(f'Unsupported adapter shader config line: {line}')
        name, options = match.groups()
        # Keep the compiler's source/include resolution relative to the original shader.
        shader = (source / f'{name}.hlsl').as_posix()
        shaders.setdefault(name.casefold(), (name, []))[1].append(f'"{shader}" {options}\n')
    if not shaders:
        raise ValueError('The adapter shader config has no shaders.')
    if shader_name and shader_name.casefold() not in shaders:
        raise ValueError(f'Unknown adapter shader: {shader_name}')
    return shaders


def build_adapter_shaders(sdk_root=DEFAULT_SDK_ROOT, shader_make_executable=DEFAULT_SHADER_MAKE,
                          dxc_executable=DEFAULT_DXC, runtime_directory=DEFAULT_RUNTIME_DIRECTORY,
                          shader_name='', jobs=8, memory_limit_gb=10, check_paths=False):
    """Compile all or one adapter shader; check_paths returns plans without writing or installing."""
    if not 1 <= jobs <= 24:
        raise ValueError('jobs must be from 1 to 24')
    if not 1 <= memory_limit_gb <= 10:
        raise ValueError('memory_limit_gb must be from 1 to 10')
    identity = assert_rtxpt_upstream(sdk_root=sdk_root)
    sdk = (REPO_ROOT / sdk_root).resolve(strict=True)
    compiler = (REPO_ROOT / dxc_executable).resolve()
    if not compiler.is_file():
        if check_paths or compiler != (REPO_ROOT / DEFAULT_DXC).resolve():
            raise FileNotFoundError(f'DXC compiler does not exist: {compiler}')
        compiler = Path(install_dxc()['Compiler'])
    shader_make = (REPO_ROOT / shader_make_executable).resolve(strict=True)
    source = (REPO_ROOT / 'renderer-rtxpt/src/main/cpp').resolve(strict=True)
    manifest = (source / 'AdapterShaders.cfg').resolve(strict=True)
    output = (REPO_ROOT / runtime_directory / 'AdapterShaders').resolve()
    if output.is_relative_to(sdk):
        raise ValueError('Adapter shader output must be outside the upstream source tree.')
    # ProcessingPasses resolves existing ../Shaders references without copying adapter sources.
    includes = [source, *(sdk / directory for directory in SDK_INCLUDE_DIRECTORIES)]
    for include in includes:
        if not include.is_dir():
            raise FileNotFoundError(f'Missing shader include directory: {include}')
    shaders = _shader_configurations(source, manifest, shader_name)
    arguments = [
        '--out', str(output), '--platform', 'DXIL', '--binaryBlob', '--outputExt', '.bin',
        '--compiler', str(compiler), '--shaderModel', '6_9', '--compilerOptions=-Qstrip_debug',
        '--hlsl2021', '--matrixRowMajor', '--jobs', str(jobs), '--retryCount', '0',
        '--project', 'AdapterShaders', '-D', 'TARGET_D3D12', '-D', 'ENABLE_DEBUG_PRINT',
    ]
    for include in includes:
        arguments.extend(('-I', str(include)))
    config_directory = (REPO_ROOT / 'build/adapter-shader-configs').resolve()
    processing = (output / PROCESSING_PASSES).resolve()
    if config_directory.is_relative_to(sdk) or processing.is_relative_to(sdk):
        raise ValueError('Adapter shader configs and blobs must be outside the upstream source tree.')
    plans = []
    # A stable config/signature per shader prevents recompiling others after a failure.
    # All permutations of a shader must share one invocation to aggregate its binary blob.
    for key, (name, content) in shaders.items():
        if shader_name and shader_name.casefold() != key:
            continue
        config_path = config_directory / f'{name}.cfg'
        blob = processing / f'{name}.bin'
        if config_path.resolve().is_relative_to(sdk) or blob.resolve().is_relative_to(sdk):
            raise ValueError(f'Adapter shader config and blob must be outside the upstream source tree: {name}')
        plans.append({'Shader': name, 'Manifest': str(config_path), 'Content': ''.join(content),
                      'Arguments': ['--config', str(config_path), *arguments], 'Binary': str(blob)})
    if check_paths:
        return {'Upstream': identity, 'ShaderMake': str(shader_make), 'Dxc': str(compiler),
                'Manifest': str(manifest), 'Output': str(output), 'Builds': plans}

    output.mkdir(parents=True, exist_ok=True)
    if not shader_name and processing.is_dir():
        expected_blobs = {f'{key}.bin' for key in shaders}
        for binary in processing.iterdir():
            name = binary.name.casefold()
            if fnmatchcase(name, 'rtr*.bin') and binary.is_file() and name not in expected_blobs:
                binary.unlink()
    config_directory.mkdir(parents=True, exist_ok=True)
    for plan in plans:
        config = Path(plan['Manifest'])
        content = plan['Content'].encode('utf-8')
        # ShaderMake treats an unchanged config's timestamp as a freshness input.
        if not config.is_file() or config.read_bytes() != content:
            config.write_bytes(content)
        status = run_bounded(shader_make, plan['Arguments'], working_directory=source, memory_limit_gb=memory_limit_gb)
        if status:
            raise RuntimeError(f"External adapter shader compilation failed: {plan['Shader']}")
        blob = Path(plan['Binary'])
        if not blob.is_file() or not blob.stat().st_size:
            raise RuntimeError(f'ShaderMake did not produce adapter blob: {blob}')
    assert_rtxpt_upstream(sdk_root=sdk_root)
    return {'AdapterShaders': str(output), 'FactoryBase': str(output), 'UpstreamUnmodified': True}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--sdk-root', default=DEFAULT_SDK_ROOT)
    parser.add_argument('--shader-make-executable', default=DEFAULT_SHADER_MAKE)
    parser.add_argument('--dxc-executable', default=DEFAULT_DXC)
    parser.add_argument('--runtime-directory', default=DEFAULT_RUNTIME_DIRECTORY)
    parser.add_argument('--shader-name', default='')
    parser.add_argument('--jobs', type=int, default=8)
    parser.add_argument('--memory-limit-gb', type=float, default=10)
    parser.add_argument('--check-paths', action='store_true')
    args = parser.parse_args(argv)
    try:
        print(json.dumps(build_adapter_shaders(**vars(args)), indent=2, ensure_ascii=False))
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f'error: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
