"""Run a Java main class inside the RTXPT native JVM host."""
import argparse
import os
from pathlib import Path
import shutil
import sys

from invoke_bounded_build import REPOSITORY, configure_utf8, run_bounded

DEFAULT_RUNTIME = 'build/upstream-rtxpt/runtime/rtxpt_v.1.9.0_binaries/bin'


def main():
    configure_utf8()
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--main-class', required=True)
    parser.add_argument('--runtime-directory', default=DEFAULT_RUNTIME, type=Path)
    parser.add_argument('--classpath-file', default='build/renderer-validation-classpath.txt', type=Path)
    parser.add_argument('--timeout-seconds', default=180, type=int)
    parser.add_argument('--application-arguments', nargs=argparse.REMAINDER, default=[])
    args = parser.parse_args()
    try:
        runtime = (REPOSITORY / args.runtime_directory).resolve()
        java = shutil.which('java.exe')
        if not java:
            raise FileNotFoundError('java.exe is not on PATH')
        jvm = Path(java).resolve().with_name('server') / 'jvm.dll'
        if not jvm.is_file() and os.getenv('JAVA_HOME'):
            jvm = Path(os.environ['JAVA_HOME']) / 'bin/server/jvm.dll'
        if not jvm.is_file():
            raise FileNotFoundError(f'Native JVM DLL is missing: {jvm}')
        classpath = (REPOSITORY / args.classpath_file).read_text(encoding='utf-8-sig').strip()
        if not classpath:
            raise ValueError(f'Empty classpath file: {args.classpath_file}')
        options = ['-Xmx512m', '-XX:-UseJVMCICompiler', '-XX:CICompilerCount=2',
                   '--enable-native-access=ALL-UNNAMED', '-Dfile.encoding=UTF-8',
                   '-Dstdout.encoding=UTF-8', '-Dstderr.encoding=UTF-8',
                   f'-Dtop.ceroxe.rt.rtxpt.runtime={runtime}']
        env = {key: value for key, value in os.environ.items() if not key.upper().startswith('RTR_JVM_')}
        env.update(RTR_JVM_DLL=str(jvm), RTR_JVM_CLASSPATH=classpath, RTR_JVM_MAIN=args.main_class,
                   RTR_JVM_ARG_COUNT=str(len(args.application_arguments)), RTR_JVM_OPTION_COUNT=str(len(options)))
        env.update({f'RTR_JVM_OPTION_{index}': value for index, value in enumerate(options)})
        env.update({f'RTR_JVM_ARG_{index}': value for index, value in enumerate(args.application_arguments)})
        return run_bounded(runtime / 'rtrenderer_jvm_host.exe', timeout_seconds=args.timeout_seconds, env=env)
    except (OSError, ValueError, RuntimeError) as exc:
        print(f'RTXPT host: {exc}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
