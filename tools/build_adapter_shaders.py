"""Compile adapter shaders with ShaderMake and DXC outside the upstream source tree."""

import argparse
import hashlib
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
INCLUDE_LINE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]', flags=re.MULTILINE)
DYNAMIC_INCLUDE_LINE = re.compile(r'^\s*#\s*include\s+(?![<"]).+', flags=re.MULTILINE)
WORLD_SHADER_MODEL = {
    'RtrWorldVisibilityVS', 'RtrWorldVisibilityPS', 'RtrWorldLayersPS',
    'RtrWorldLighting', 'RtrWorldShading',
    'RtrWorldAligned', 'RtrWorldPackedLighting', 'RtrWorldTile16', 'RtrWorldTile32',
    'RtrWorldClassify', 'RtrWorldOrdinary', 'RtrWorldLayered', 'RtrWorldAdaptive', 'RtrWorldStream',
    'RtrWorldFluxDeposit', 'RtrWorldFluxResolve',
}


def _file_digest(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.hexdigest()


def _shader_input_digest(plan, source, include_directories, compiler, shader_make, manifest):
    """Hash a shader's transitive literal includes and build inputs, never mtimes."""
    digest = hashlib.sha256()
    digest.update(b'adapter-shader-input-v1\0')
    for label, value in ((b'manifest\0', plan['Content'].encode('utf-8')),
                         (b'arguments\0', json.dumps(plan['Arguments'], sort_keys=True).encode('utf-8'))):
        digest.update(label)
        digest.update(value)
        digest.update(b'\0')
    digest.update(b'manifest-file\0')
    digest.update(_file_digest(manifest).encode('ascii'))
    for tool in (shader_make, compiler):
        digest.update(b'tool\0')
        digest.update(str(tool).encode('utf-8'))
        digest.update(_file_digest(tool).encode('ascii'))

    visited = set()
    conservative = False

    def visit(path):
        nonlocal conservative
        path = path.resolve(strict=True)
        if path in visited:
            return
        visited.add(path)
        data = path.read_bytes()
        digest.update(b'file\0' + str(path).encode('utf-8') + b'\0' + hashlib.sha256(data).digest())
        text = data.decode('utf-8', errors='replace')
        if DYNAMIC_INCLUDE_LINE.search(text):
            conservative = True
        for delimiter, include_name in INCLUDE_LINE.findall(text):
            candidates = ([path.parent / include_name] if delimiter == '"' else [])
            candidates.extend(directory / include_name for directory in include_directories)
            resolved = next((candidate for candidate in candidates if candidate.is_file()), None)
            if resolved is None:
                # An unresolved include may be supplied by an external SDK/toolchain.
                conservative = True
                digest.update(b'unresolved-include\0' + include_name.encode('utf-8') + b'\0')
                continue
            visit(resolved)

    visit(source / f"{plan['Shader']}.hlsl")
    if conservative:
        # Macro-generated or SDK-provided includes have no reliable static edge.
        # Hashing the candidate include trees makes this case fail safe.
        for directory in include_directories:
            for path in sorted(directory.rglob('*')):
                if path.is_file() and path.suffix.lower() in {'.h', '.hlsl', '.hlsli', '.inc'}:
                    digest.update(b'conservative-file\0' + str(path).encode('utf-8') + b'\0')
                    digest.update(_file_digest(path).encode('ascii'))
    return digest.hexdigest()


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
    source = (REPO_ROOT / 'renderer-rtxpt-adapter/src/main/cpp').resolve(strict=True)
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
        '--compiler', str(compiler), '--compilerOptions=-Qstrip_debug',
        '--hlsl2021', '--matrixRowMajor', '--jobs', str(jobs), '--retryCount', '0',
        '--project', 'AdapterShaders', '-D', 'TARGET_D3D12', '-D', 'ENABLE_DEBUG_PRINT',
    ]
    for include in includes:
        arguments.extend(('-I', str(include)))
    config_directory = (REPO_ROOT / 'build/adapter-shader-configs').resolve()
    signature_directory = (REPO_ROOT / 'build/adapter-shader-signatures').resolve()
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
        model = '6_5' if name in WORLD_SHADER_MODEL else '6_9'
        plans.append({'Shader': name, 'Manifest': str(config_path), 'Content': ''.join(content),
                      'Arguments': ['--config', str(config_path), '--shaderModel', model, *arguments], 'Binary': str(blob),
                      'Signature': str(signature_directory / f'{name}.json')})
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
        blob = Path(plan['Binary'])
        signature_path = Path(plan['Signature'])
        input_digest = _shader_input_digest(plan, source, includes, compiler, shader_make, manifest)
        cached = None
        try:
            cached = json.loads(signature_path.read_text(encoding='utf-8'))
        except (OSError, ValueError):
            pass
        if (cached and cached.get('Input') == input_digest and blob.is_file() and blob.stat().st_size
                and cached.get('Output') == _file_digest(blob)):
            continue
        # Put the content fingerprint in ShaderMake's config: even a source edit
        # with a preserved/older mtime invalidates ShaderMake's own freshness check.
        config_content = content + f'// Input fingerprint: {input_digest}\n'.encode('ascii')
        if not config.is_file() or config.read_bytes() != config_content:
            config.write_bytes(config_content)
        status = run_bounded(shader_make, plan['Arguments'], working_directory=source, memory_limit_gb=memory_limit_gb)
        if status:
            raise RuntimeError(f"External adapter shader compilation failed: {plan['Shader']}")
        if not blob.is_file() or not blob.stat().st_size:
            raise RuntimeError(f'ShaderMake did not produce adapter blob: {blob}')
        signature_path.parent.mkdir(parents=True, exist_ok=True)
        signature = json.dumps({'Input': input_digest, 'Output': _file_digest(blob)}, sort_keys=True)
        temporary_signature = signature_path.with_suffix('.json.tmp')
        temporary_signature.write_text(signature + '\n', encoding='utf-8')
        temporary_signature.replace(signature_path)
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
