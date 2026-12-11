"""Install and verify the pinned Windows DXC distribution used by RTXPT."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from urllib.request import ProxyHandler, build_opener
from zipfile import ZipFile


REPO_ROOT = Path(__file__).resolve().parent.parent
VERSION = '1.10.2611.19'
TOOL_DIRECTORY = Path('build/toolchain/dxc-1.10.2611')
DEFAULT_DXC = TOOL_DIRECTORY / 'bin/x64/dxc.exe'
ARCHIVE_NAME = 'dxc_2026_11_26.zip'
ARCHIVE_URL = f'https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/{ARCHIVE_NAME}'
ARCHIVE_SHA256 = 'c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113'
FILE_SHA256 = {
    'dxc.exe': 'b72f208e5df4d40c7eb52a241942f49f88dccc377af6701b4b575f80a8b1cc0c',
    'dxcompiler.dll': '518cca724267f5d89e1ab5610b70cdcb29311ed65bb9f20ce956f451e7245238',
    'dxil.dll': '5f85c590a2580c261c8969d1667b8ffeb9bd4bb4e983e067ec880ae4e7039b85',
}
DOWNLOAD_TIMEOUT_SECONDS = 60
VERSION_TIMEOUT_SECONDS = 30


def _sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.hexdigest()


def _first_mismatched_file(binary_directory):
    for name, digest in FILE_SHA256.items():
        path = binary_directory / name
        if not path.is_file() or _sha256(path) != digest:
            return name
    return None


def _compiler_version(compiler):
    return subprocess.run([compiler, '--version'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          encoding='utf-8', errors='replace', timeout=VERSION_TIMEOUT_SECONDS, check=False)


def _download(archive, proxy):
    opener = build_opener(ProxyHandler({'https': proxy, 'http': proxy}) if proxy else ProxyHandler())
    with opener.open(ARCHIVE_URL, timeout=DOWNLOAD_TIMEOUT_SECONDS) as response, archive.open('wb') as output:
        shutil.copyfileobj(response, output)


def install_dxc(proxy=''):
    """Return the compiler path, version and pin metadata after validating all binaries."""
    tool_root = REPO_ROOT / TOOL_DIRECTORY
    toolchain_root = tool_root.parent
    compiler = REPO_ROOT / DEFAULT_DXC
    archive = toolchain_root / ARCHIVE_NAME
    result = {'Compiler': str(compiler), 'Version': VERSION, 'ArchiveSha256': ARCHIVE_SHA256}
    if (tool_root.resolve() != toolchain_root.resolve() / tool_root.name
            or archive.resolve() != toolchain_root.resolve() / archive.name):
        raise ValueError('DXC install directory and archive must stay inside build/toolchain.')

    if _first_mismatched_file(compiler.parent) is None:
        try:
            version = _compiler_version(compiler)
        except (OSError, subprocess.TimeoutExpired):
            pass  # A verified installation that cannot run is not usable.
        else:
            if version.returncode == 0 and VERSION in version.stdout:
                return {**result, 'AlreadyInstalled': True}

    if tool_root.exists():
        shutil.rmtree(tool_root)
    archive.unlink(missing_ok=True)
    toolchain_root.mkdir(parents=True, exist_ok=True)
    installed = False
    try:
        _download(archive, proxy or os.environ.get('HTTPS_PROXY') or os.environ.get('HTTP_PROXY'))
        download_hash = _sha256(archive)
        if download_hash != ARCHIVE_SHA256:
            raise ValueError(f'DXC release SHA-256 mismatch: {download_hash}')
        with ZipFile(archive) as release:
            release.extractall(tool_root)
        mismatch = _first_mismatched_file(compiler.parent)
        if mismatch:
            raise ValueError(f'DXC release file verification failed: {mismatch}')
        version = _compiler_version(compiler)
        if version.returncode != 0 or VERSION not in version.stdout:
            raise ValueError(f'Unexpected DXC version: {version.stdout.strip()}')
        installed = True
        return {**result, 'AlreadyInstalled': False}
    finally:
        archive.unlink(missing_ok=True)
        if not installed and tool_root.exists():
            shutil.rmtree(tool_root)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--proxy', default='', help='Proxy URL; defaults to HTTPS_PROXY, then HTTP_PROXY.')
    args = parser.parse_args(argv)
    try:
        print(json.dumps(install_dxc(**vars(args)), indent=2, ensure_ascii=False))
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f'error: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
