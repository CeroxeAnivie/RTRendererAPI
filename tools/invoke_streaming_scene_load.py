"""Compile or run the fixed streaming workload with reusable test class bytes."""

import argparse
import os
import sys
import time
import uuid

from native_scene_tools import MEMORY_LIMIT_GIB, REPO, bounded_run, checked_bounded_run, full_path, run_cli
from streaming_scene_contract import (CLASS_PATTERN, MAIN_CLASS, PACKAGE, Workload, add_workload_arguments,
                                     json_text, read_gpu_baseline, read_result, save_json, sha256, timestamp_utc)

SOURCE = REPO / 'renderer-rtxpt-adapter/src/test/java' / PACKAGE / 'RtxptStreamingWorkload.java'
FIXED_SOURCES = 45000
FIXED_MESHES = 3662
IDLE_WAIT_SECONDS = 30


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--output-directory', default='build/reports/streaming-scene-load')
    parser.add_argument('--class-path', required=True, help='explicit platform-separated artifact classpath')
    parser.add_argument('--runtime-directory', default='')
    parser.add_argument('--test-classes-directory', default='build/streaming-scene-load-classes')
    parser.add_argument('--java', default='java.exe')
    parser.add_argument('--java-compiler', default='javac.exe')
    parser.add_argument('--comparison-id', default='')
    add_workload_arguments(parser)
    for switch in ('compile-only', 'packaged', 'require-idle', 'check-paths'):
        parser.add_argument(f'--{switch}', action='store_true')
    return parser.parse_args()


def wait_for_gpu(require_idle):
    deadline = time.monotonic() + IDLE_WAIT_SECONDS
    while True:
        gpu = read_gpu_baseline('powerDrawWatts')
        if not require_idle or gpu.idle:
            return gpu
        time.sleep(0.5)
        if time.monotonic() >= deadline:
            return gpu


def named_identity(path):
    return dict(name=path.name, sha256=sha256(path).upper(), bytes=path.stat().st_size)


def main():
    args = parse_args()
    workload = Workload.from_args(args, sources=FIXED_SOURCES, meshes=FIXED_MESHES)
    classes = full_path(args.test_classes_directory)
    output = full_path(args.output_directory) / workload.tag
    if '*' in args.class_path:
        raise ValueError('Use an explicit fixed artifact classpath, not a wildcard')
    entries = [full_path(entry) for entry in args.class_path.split(os.pathsep)]
    classpath = os.pathsep.join(map(str, entries))
    if not (args.packaged or args.compile_only or args.runtime_directory):
        raise ValueError('Specify --runtime-directory or --packaged explicitly')
    runtime = full_path(args.runtime_directory) if args.runtime_directory else None
    if args.check_paths:
        print(json_text(dict(Source=str(SOURCE), MainClass=MAIN_CLASS, Classes=str(classes), Output=str(output),
                             CaseTag=workload.tag, Runtime=str(runtime) if runtime else '', ClassPath=classpath,
                             CompileOnly=args.compile_only, SourceModel=workload.source_model,
                             StaticSources=workload.static_sources, DynamicSources=workload.dynamic_sources,
                             FlowPerFrame=workload.flow_per_frame, MaterialCount=workload.material_count,
                             ExportRaw=workload.export_raw, RequireTarget=workload.require_target, WorkloadKey=workload.key)))
        return
    if args.compile_only:
        classes.mkdir(parents=True, exist_ok=True)
        checked_bounded_run('Streaming fixture compile', args.java_compiler,
                            ['-encoding', 'UTF-8', '-cp', classpath, '-d', classes, SOURCE])
        print('STREAMING_COMPILE PASS noRenderer=true reuseTheseClassBytes=true')
        return

    package = classes / PACKAGE
    class_files = sorted((path for path in package.glob(CLASS_PATTERN) if path.is_file()),
                         key=lambda path: path.name.casefold())
    if not (package / 'RtxptStreamingWorkload.class').is_file():
        raise RuntimeError('--compile-only must produce the fixed test classes before a run')
    environment_file = output / 'environment.json'
    if environment_file.exists():
        raise RuntimeError('Choose a fresh output directory; previous measurements are never overwritten')
    output.mkdir(parents=True, exist_ok=True)
    class_identity = [named_identity(path) for path in class_files]
    classpath_identity = [dict(name=entry.name, sha256=sha256(entry).upper()) if entry.is_file() else
                          dict(name=entry.name, directory=True, identity='unhashed-directory') for entry in entries]
    runtime_identity = []
    if not args.packaged:
        if not runtime.is_dir():
            raise RuntimeError('The explicit runtime directory is missing')
        runtime_identity = [named_identity(path) for path in sorted(runtime.iterdir(), key=lambda path: path.name.casefold())
                            if path.is_file() and path.suffix.lower() in ('.dll', '.exe')]
    comparison_id = args.comparison_id or uuid.uuid4().hex
    gpu = wait_for_gpu(args.require_idle)
    save_json(environment_file, dict(
        schema='streaming-scene-load-environment-v3', comparisonId=comparison_id,
        comparisonKey=f'{comparison_id}|{workload.key}', caseTag=workload.tag, mainClass=MAIN_CLASS,
        **workload.fields(), timestampUtc=timestamp_utc(), testClasses=class_identity, classpath=classpath_identity,
        runtime=runtime_identity, gpuBaselinePercent=gpu.percent, gpuBaselineKnown=gpu.known,
        gpuInitialPeakPercent=gpu.peak, absolutePerformanceComparisonAllowed=gpu.idle,
        hardware=gpu.hardware[-1] if gpu.hardware else None, jobMemoryLimitGiB=MEMORY_LIMIT_GIB,
        maximumHeapGiB=2, frameCap='NONE', vsync=False, backgroundWindow=True, cpuFrameReadback=False,
        diagnosticLevel='DEEP', measurement='pipeline apply-to-fresh and complete simulation wall are separate; both must reach 180 Hz; neither is application FPS',
        runtimePrecompiledRequired=True, directoryClasspathRequiresExternalArtifactIdentity=any(
            entry.get('directory') for entry in classpath_identity)))
    if args.require_idle and not gpu.idle:
        raise RuntimeError('Initial GPU baseline is unavailable or exceeds 10%; clean comparison was not started')
    if not gpu.idle:
        print('WARNING: Initial GPU is busy or unknown; use only relative stage analysis, not absolute frame-rate gains',
              file=sys.stderr)

    application = workload.fixture_arguments(output)
    arguments = ['-Xmx2g', '--enable-native-access=ALL-UNNAMED', '-Dfile.encoding=UTF-8']
    if not args.packaged:
        arguments.append(f'-Dtop.ceroxe.rt.rtxpt.runtime={runtime}')
    arguments += ['-cp', f'{classes}{os.pathsep}{classpath}', MAIN_CLASS, *application]
    save_json(output / 'host-arguments.json', dict(mainClass=MAIN_CLASS, applicationArguments=application,
                                                 javaArguments=arguments, workloadKey=workload.key))
    env = dict(os.environ, RTR_RTXPT_BACKGROUND_WINDOW='1', RTR_RTXPT_GPU_PROFILE=str(output / 'gpu-stream.csv'),
               RTR_RTXPT_GPU_PROFILE_STRIDE='1', RTR_RTXPT_REQUIRE_PRECOMPILED='1')
    exit_code = bounded_run(args.java, arguments, env=env)
    result = read_result(output / 'result.json')
    status = dict(exitCode=exit_code, **workload.fields(), **workload.assess(exit_code, result, gpu.idle))
    del status['exportRaw']  # The v3 status schema records this via workloadKey.
    save_json(output / 'run-status.json', status)
    if not status['success']:
        raise RuntimeError(f'Streaming load failed or target is unqualified: {workload.tag}; inspect result.json and run-status.json')


if __name__ == '__main__':
    run_cli(main)
