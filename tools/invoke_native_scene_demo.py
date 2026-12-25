"""Start one native API consumer demo under the process-tree memory limit."""

import argparse
import json
import os
from pathlib import Path
import shutil

from native_scene_tools import DEFAULT_CLASSPATH_FILE, DEFAULT_RUNTIME, REPO, bounded_run, run_cli

MAIN_CLASS = 'top.ceroxe.rt.renderer.rtxpt.examples.NativeSceneDemo'


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--scene', type=str.lower, default='balls',
                        choices=['balls', 'mixed', 'glass', 'nested', 'absorption', 'rough', 'ior'])
    parser.add_argument('--transport', type=str.lower, choices=['scene', 'official'], default='scene')
    parser.add_argument('--hidden', action='store_true')
    parser.add_argument('--check-paths', action='store_true', help='validate prepared inputs without launching')
    args = parser.parse_args()
    native = REPO / DEFAULT_RUNTIME
    host_exe = native / 'rtrenderer_jvm_host.exe'
    classpath_file = REPO / DEFAULT_CLASSPATH_FILE
    java = shutil.which('java.exe')
    if java is None:
        raise RuntimeError('java.exe not found on PATH')
    jvm = Path(java).parent / 'server/jvm.dll'
    for path in (host_exe, native / 'rtrenderer_rtxpt.dll', classpath_file, jvm):
        if not path.is_file():
            raise RuntimeError(f'Missing prepared demo input: {path}')
    classpath = classpath_file.read_text(encoding='utf-8-sig').strip()
    entries = [Path(entry) for entry in classpath.split(os.pathsep)]
    # Absent resource output directories are valid for NO-SOURCE source sets.
    for entry in entries:
        if entry.suffix.lower() == '.jar' and not entry.is_file():
            raise RuntimeError(f'Missing classpath archive: {entry}')
    demo_class = Path(*MAIN_CLASS.split('.')).with_suffix('.class')
    if not any((entry / demo_class).is_file() for entry in entries):
        raise RuntimeError('Demo classes are not prepared; run :renderer-rtxpt-adapter:rtxptReleaseValidationClasspath first')
    if args.check_paths:
        print(json.dumps(dict(Scene=args.scene, Transport=args.transport, Executable=str(host_exe),
                              Main=MAIN_CLASS, Hidden=args.hidden, FrameGeneration='demo default: preferred 2x',
                              AutomaticNextScene=False, LaunchPerformed=False), ensure_ascii=False, indent=2))
        return
    application = ['--scene', args.scene, '--transport', args.transport, '--hidden', str(args.hidden).lower()]
    options = ['-Xmx512m', '-XX:-UseJVMCICompiler', '--enable-native-access=ALL-UNNAMED',
               '-Dfile.encoding=UTF-8', f'-Dtop.ceroxe.rt.rtxpt.runtime={native}']
    env = dict(os.environ, RTR_JVM_DLL=str(jvm), RTR_JVM_CLASSPATH=classpath, RTR_JVM_MAIN=MAIN_CLASS,
               RTR_JVM_ARG_COUNT=str(len(application)), RTR_JVM_OPTION_COUNT=str(len(options)))
    env.update({f'RTR_JVM_ARG_{i}': arg for i, arg in enumerate(application)})
    env.update({f'RTR_JVM_OPTION_{i}': opt for i, opt in enumerate(options)})
    return bounded_run(host_exe, working_directory=REPO, env=env)


if __name__ == '__main__':
    run_cli(main)
