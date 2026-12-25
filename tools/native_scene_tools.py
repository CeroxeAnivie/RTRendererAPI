"""Process and CLI primitives for the native self-tests and scene tools."""

import os
from pathlib import Path
import subprocess
import sys

TOOLS = Path(__file__).resolve().parent
REPO = TOOLS.parent
DEFAULT_RUNTIME = 'build/upstream-rtxpt/runtime/rtxpt_v.1.9.0_binaries/bin'
DEFAULT_CLASSPATH_FILE = 'build/renderer-validation-classpath.txt'
MEMORY_LIMIT_GIB = 10


def full_path(path):
    return Path(os.path.abspath(REPO / path))


def bounded_run(executable, arguments=(), *, working_directory=None, env=None):
    command = [sys.executable, str(TOOLS / 'invoke_bounded_build.py'),
               '--memory-limit-gb', str(MEMORY_LIMIT_GIB)]
    if working_directory is not None:
        command.extend(['--working-directory', str(working_directory)])
    command.extend(['--file-path', str(executable), '--argument-list', *map(str, arguments)])
    return subprocess.run(command, env=env).returncode


def checked_bounded_run(stage, executable, arguments=()):
    code = bounded_run(executable, arguments)
    if code:
        raise RuntimeError(f'{stage} failed: {code}')


def cpp_selftest(compiler, directory, source, name, label, *, include=None):
    output = REPO / 'build' / directory
    output.mkdir(parents=True, exist_ok=True)
    executable = output / f'{name}.exe'
    arguments = ['/nologo', '/std:c++20', '/EHsc', '/O2', '/utf-8']
    if include is not None:
        arguments.append(f'/I{include}')
    arguments.extend([REPO / 'renderer-rtxpt-adapter/src/main/cpp' / source,
                      f'/Fe:{executable}', f'/Fo:{output / (name + ".obj")}'])
    checked_bounded_run(f'{label} compile', compiler, arguments)
    checked_bounded_run(f'{label} selftest', executable)
    return output


def run_cli(main):
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding='utf-8')
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, ValueError) as error:
        print(error, file=sys.stderr)
        raise SystemExit(1) from None
