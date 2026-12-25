"""Configure and build the pinned RTXPT source export without editing it."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from assert_rtxpt_authorized_patches import assert_rtxpt_authorized_patches
from assert_rtxpt_upstream import assert_rtxpt_upstream
from invoke_bounded_build import run_bounded


REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_SDK_ROOT = 'build/upstream-rtxpt/source'
DEFAULT_BUILD_ROOT = 'build/upstream-rtxpt/native'
DEFAULT_RUNTIME_DIRECTORY = 'build/upstream-rtxpt/runtime/rtxpt_v.1.9.0_binaries/bin'
MIN_CMAKE_VERSION = (4, 1, 0)
DEFAULT_CMAKE = REPO_ROOT / 'build/native-build-tools/cmake-4.5.1-windows-x86_64/bin/cmake.exe'
CONFIGURATION_RECEIPT_FORMAT = 'rtr-successful-cmake-configuration-v1'


def _resolve(value):
    path = Path(value)
    return (path if path.is_absolute() else REPO_ROOT / path).resolve()


def _version_tuple(text):
    match = re.search(r'(?m)^cmake version (\d+\.\d+\.\d+)', text)
    return tuple(map(int, match.group(1).split('.'))) if match else None


def resolve_cmake(override=''):
    """Find a working CMake 4.1+ executable, honoring the explicit override."""
    origin = '-CMakeExecutable' if override else 'CMAKE_EXECUTABLE'
    configured = override or os.environ.get('CMAKE_EXECUTABLE', '')
    if configured:
        candidates = [_resolve(configured)]
    else:
        candidates = [DEFAULT_CMAKE]
        for directory in os.get_exec_path():
            candidates.append(Path(directory) / ('cmake.exe' if os.name == 'nt' else 'cmake'))
        if os.name == 'nt':
            import ctypes
            import winreg
            for hive in (winreg.HKEY_CURRENT_USER, winreg.HKEY_LOCAL_MACHINE):
                key_path = r'SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\cmake.exe'
                try:
                    with winreg.OpenKey(hive, key_path) as key:
                        candidates.append(Path(winreg.QueryValue(key, None)))
                except OSError:
                    pass
            for directory in (os.environ.get('ProgramFiles'), os.environ.get('ProgramFiles(x86)')):
                if directory:
                    candidates.append(Path(directory) / 'CMake/bin/cmake.exe')
            for drive in 'ABCDEFGHIJKLMNOPQRSTUVWXYZ':
                root = f'{drive}:\\'
                if ctypes.windll.kernel32.GetDriveTypeW(root) == 3:  # DRIVE_FIXED
                    candidates.append(Path(root) / 'CMake/bin/cmake.exe')

    rejected = []
    seen = set()
    for candidate in candidates:
        path = candidate.resolve()
        if path in seen:
            continue
        seen.add(path)
        if not path.is_file():
            if configured:
                rejected.append(f'File does not exist: {path}')
            continue
        try:
            process = subprocess.run([str(path), '--version'], capture_output=True, text=True,
                                     encoding='utf-8', errors='replace', timeout=30, check=False)
            output = process.stdout + process.stderr
            version = _version_tuple(output)
            if process.returncode == 0 and version and version >= MIN_CMAKE_VERSION:
                return str(path)
            rejected.append(f'{path} (version output: {output.strip()})')
        except (OSError, subprocess.SubprocessError) as failure:
            rejected.append(f'{path} ({failure})')
    hint = 'Use --cmake-executable, Gradle -PcmakeExecutable=<path>, or set CMAKE_EXECUTABLE.'
    if configured:
        raise ValueError(f'Invalid CMake from {origin}. CMake 4.1.0 or newer is required. '
                         f'{"; ".join(rejected)}. {hint}')
    detail = f' Rejected: {"; ".join(rejected)}.' if rejected else ''
    raise FileNotFoundError('CMake 4.1.0 or newer was not found in bundled tools, PATH, Windows App Paths, '
                            f'Program Files, or fixed-drive CMake/bin directories.{detail} {hint}')


def _configuration_inputs():
    paths = [
        Path(__file__), Path(__file__).with_name('RtxptBridgeProject.cmake'),
        Path(__file__).with_name('RtxptPackagedShaders.cmake'),
        Path(__file__).with_name('PackagedShaderVariants.py'),
        Path(__file__).with_name('RtxptProgressPatch.cmake'),
        Path(__file__).with_name('RtxptOfflinePatch.cmake'),
        Path(__file__).with_name('RtxptPipelineCachePatch.cmake'),
        Path(__file__).with_name('assert_rtxpt_authorized_patches.py'),
        Path('renderer-rtxpt-adapter/src/main/cpp/CMakeLists.txt'),
        Path('renderer-rtxpt-adapter/src/main/cpp/rtxpt_d3d12_pipeline_cache.h'),
    ]
    paths.extend(Path('tools/patches') / name for name in (
        'progress-noninteractive.patch', 'streamline-offline-preferences.patch',
        'streamline-offline-preferences.json', 'streamline-offline-device.patch',
        'streamline-offline-device.json', 'runtime-root-lookup.patch', 'runtime-root-lookup.json',
        'embedded-window.patch', 'embedded-window.json'))
    return [path if path.is_absolute() else REPO_ROOT / path for path in paths]


def _fingerprint(expected_cache, inputs):
    parts = [f'{key}={expected_cache[key]}' for key in sorted(expected_cache)]
    parts.extend(f'{path}={hashlib.sha256(path.read_bytes()).hexdigest()}' for path in inputs)
    return hashlib.sha256('\n'.join(parts).encode('utf-8')).hexdigest()


def _cache_values(cache_path):
    values = {}
    for line in cache_path.read_text(encoding='utf-8').splitlines():
        match = re.match(r'^([^#/:][^:]*):[^=]+=(.*)$', line)
        if match:
            values[match.group(1)] = match.group(2)
    return values


def _cache_matches(cache_path, expected):
    if not cache_path.is_file():
        return False
    cache = _cache_values(cache_path)
    for key, value in expected.items():
        actual = cache.get(key, '')
        if key not in ('CMAKE_GENERATOR', 'CMAKE_GENERATOR_PLATFORM'):
            actual, value = actual.replace('\\', '/').rstrip('/'), value.replace('\\', '/').rstrip('/')
        if actual.casefold() != str(value).casefold():
            return False
    return True


def build_rtxpt_upstream(sdk_root=DEFAULT_SDK_ROOT, build_root=DEFAULT_BUILD_ROOT,
                         cmake_executable='', target=None, runtime_directory=DEFAULT_RUNTIME_DIRECTORY,
                         memory_limit_gb=10, with_bridge=False, configure_only=False, check_paths=False):
    """Configure/build RTXPT; check_paths validates dependencies without configuring."""
    if not 1 <= memory_limit_gb <= 10:
        raise ValueError('memory_limit_gb must be from 1 to 10')
    cmake = resolve_cmake(cmake_executable)
    source = assert_rtxpt_upstream(sdk_root=sdk_root)
    source_path = Path(source['SdkRoot']).resolve()
    build = _resolve(build_root)
    if build.is_relative_to(source_path):
        raise ValueError('RTXPT build directory must be outside the upstream source tree.')
    if with_bridge:
        assert_rtxpt_authorized_patches(sdk_root=source_path, build_root=build)
    targets = [target] if isinstance(target, str) else list(target or ['RtxptCore'])
    if check_paths:
        return {'Source': source, 'CMake': cmake, 'BuildRoot': str(build),
                'Targets': targets, 'MemoryLimitGB': memory_limit_gb}

    configure = ['-S', str(source_path), '-B', str(build), '-G', 'Visual Studio 17 2022', '-A', 'x64']
    expected = {
        'CMAKE_HOME_DIRECTORY': str(source_path), 'CMAKE_GENERATOR': 'Visual Studio 17 2022',
        'CMAKE_GENERATOR_PLATFORM': 'x64', 'CMAKE_PROJECT_RTXPathTracing_INCLUDE': '',
        'RTR_BRIDGE_SOURCE': '', 'RTR_RUNTIME_DIRECTORY': '',
    }
    if with_bridge:
        hook = Path(__file__).with_name('RtxptBridgeProject.cmake').resolve()
        bridge = _resolve('renderer-rtxpt-adapter/src/main/cpp')
        runtime = _resolve(runtime_directory)
        configure.extend([f'-DCMAKE_PROJECT_RTXPathTracing_INCLUDE={hook}', f'-DRTR_BRIDGE_SOURCE={bridge}',
                          f'-DRTR_RUNTIME_DIRECTORY={runtime}', '-DTRACY_ENABLE:BOOL=OFF'])
        expected.update({'CMAKE_PROJECT_RTXPathTracing_INCLUDE': str(hook), 'RTR_BRIDGE_SOURCE': str(bridge),
                         'RTR_RUNTIME_DIRECTORY': str(runtime), 'TRACY_ENABLE': 'OFF'})
    else:
        configure.extend(['-UCMAKE_PROJECT_RTXPathTracing_INCLUDE', '-URTR_BRIDGE_SOURCE',
                          '-URTR_RUNTIME_DIRECTORY', '-UTRACY_ENABLE'])
        expected['TRACY_ENABLE'] = 'ON'

    receipt_path = build / 'rtrenderer-configuration.json'
    cache_path = build / 'CMakeCache.txt'
    fingerprint = _fingerprint(expected, _configuration_inputs())
    configuration_matches = False
    if cache_path.exists() and receipt_path.exists():
        try:
            receipt = json.loads(receipt_path.read_text(encoding='utf-8'))
            configuration_matches = (isinstance(receipt, dict) and receipt.get('success') is True
                                     and receipt.get('fingerprint') == fingerprint and _cache_matches(cache_path, expected))
            if configuration_matches and with_bridge:
                assert_rtxpt_authorized_patches(sdk_root=source_path, build_root=build, require_generated=True)
        except (OSError, ValueError, RuntimeError):
            configuration_matches = False

    if configure_only or not configuration_matches:
        receipt_path.unlink(missing_ok=True)
        status = run_bounded(cmake, configure, working_directory=REPO_ROOT,
                             memory_limit_gb=memory_limit_gb)
        if status:
            raise RuntimeError('Official RTXPT configuration failed.')
    else:
        print('Reusing matching upstream CMake configuration; the build system still checks source dependencies.')

    assert_rtxpt_upstream(sdk_root=sdk_root)
    if with_bridge:
        assert_rtxpt_authorized_patches(sdk_root=source_path, build_root=build, require_generated=True)
    receipt_path.write_text(json.dumps({'format': CONFIGURATION_RECEIPT_FORMAT, 'success': True,
                                        'fingerprint': fingerprint}), encoding='utf-8')
    if configure_only:
        return None

    arguments = ['--build', str(build), '--config', 'Release', '--parallel', '1', '--target', *targets]
    environment = os.environ.copy()
    environment['_CL_'] = (environment.get('_CL_', '') + ' /utf-8 /MP1').strip()
    status = run_bounded(cmake, arguments, working_directory=REPO_ROOT,
                         memory_limit_gb=memory_limit_gb, env=environment)
    if status:
        raise RuntimeError('Official RTXPT target build failed.')
    result = assert_rtxpt_upstream(sdk_root=sdk_root)
    if with_bridge:
        patches = assert_rtxpt_authorized_patches(sdk_root=source_path, build_root=build, require_generated=True)
        return {'Source': result, 'AuthorizedPatches': patches}
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--sdk-root', default=DEFAULT_SDK_ROOT)
    parser.add_argument('--build-root', default=DEFAULT_BUILD_ROOT)
    parser.add_argument('--cmake-executable', default='')
    parser.add_argument('--target', nargs='+', default=['RtxptCore'])
    parser.add_argument('--runtime-directory', default=DEFAULT_RUNTIME_DIRECTORY)
    parser.add_argument('--memory-limit-gb', type=float, default=10)
    parser.add_argument('--with-bridge', action='store_true')
    parser.add_argument('--configure-only', action='store_true')
    parser.add_argument('--check-paths', action='store_true')
    args = vars(parser.parse_args(argv))
    if args['memory_limit_gb'] < 1 or args['memory_limit_gb'] > 10:
        parser.error('--memory-limit-gb must be from 1 to 10')
    try:
        result = build_rtxpt_upstream(**args)
        if result is not None:
            print(json.dumps(result, indent=2, ensure_ascii=False, default=str))
        return 0
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f'error: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
