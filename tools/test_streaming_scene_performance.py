"""Run the existing serial streaming-scene fixture without building code or shaders."""

import argparse
from itertools import product
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

from native_scene_tools import DEFAULT_CLASSPATH_FILE, DEFAULT_RUNTIME, MEMORY_LIMIT_GIB, REPO, TOOLS, full_path, run_cli
from streaming_scene_contract import (CLASS_PATTERN, MAIN_CLASS, PACKAGE, Workload, add_workload_arguments,
                                      json_text, ranged_int, read_gpu_baseline, read_result, save_json, sha256, timestamp_utc)
from streaming_scene_report import PerformanceReport

HOST = TOOLS / 'invoke_rtxpt_host.py'
RUNTIME_FILES = ('rtrenderer_rtxpt.dll', 'rtrenderer_jvm_host.exe', 'PrecompiledShaders/index.tsv',
                 'PrecompiledShaders/globals.txt', 'PrecompiledShaders/sources.tsv')
LAUNCHER = '''from pathlib import Path
import json
import subprocess
import sys

config = json.loads(Path(__file__).with_name('host-arguments.json').read_text(encoding='utf-8'))
raise SystemExit(subprocess.run([
    sys.executable, config['hostRunner'], '--main-class', config['mainClass'],
    '--runtime-directory', config['runtimeDirectory'], '--classpath-file', config['classpathFile'],
    '--timeout-seconds', str(config['timeoutSeconds']),
    '--application-arguments', *config['applicationArguments'],
]).returncode)
'''


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--runtime-directory', default=DEFAULT_RUNTIME)
    parser.add_argument('--baseline-runtime-directory', default='')
    parser.add_argument('--baseline-classpath-file', default='')
    parser.add_argument('--classpath-file', default=DEFAULT_CLASSPATH_FILE)
    parser.add_argument('--output-directory', default='build/reports/streaming-scene-performance')
    parser.add_argument('--profiles', type=str.lower, nargs='+', choices=['medium', 'fast'], default=['medium', 'fast'])
    parser.add_argument('--diagnostics', type=str.upper, nargs='+', choices=['OFF', 'DEEP'], default=['OFF', 'DEEP'])
    parser.add_argument('--run-order', type=str.lower, choices=['baseline-first', 'current-first'], default='baseline-first')
    parser.add_argument('--collect-gpu-timing', action='store_true')
    for name, low, high, default in (
        ('meshes', 2, 65536, 3662), ('admission-batches', 1, 65536, 1), ('sources', 1, 262144, 45000),
        ('ticks', 1, 3600, 60), ('frames-per-tick', 1, 32, 9), ('warmup-frames', 0, 3600, 30),
        ('stationary-frames', 1, 3600, 90), ('texture-size', 16, 4096, 1024), ('timeout-seconds', 1, 86400, 900),
    ):
        parser.add_argument(f'--{name}', type=ranged_int(low, high), default=default)
    parser.add_argument('--deform-geometry', action=argparse.BooleanOptionalAction, default=True)
    add_workload_arguments(parser)
    parser.add_argument('--require-idle', action='store_true')
    parser.add_argument('--check-paths', action='store_true')
    return parser.parse_args()


def fixed_entries(path, label):
    classpath = path.read_text(encoding='utf-8-sig').strip()
    if '*' in classpath:
        raise ValueError(f'{label} must name fixed entries, without wildcards')
    return [full_path(item) for item in classpath.split(os.pathsep)]


def class_files(paths):
    return sorted((path for path in paths if path.is_file()), key=lambda path: str(path).casefold())


def fixture_identities(classpath):
    paths = class_files(path for entry in fixed_entries(classpath, 'Classpath')
                        for path in (entry / PACKAGE).glob(CLASS_PATTERN))
    if not paths:
        raise RuntimeError('The already-compiled RtxptStreamingWorkload classes are missing')
    return [dict(path=str(path), sha256=sha256(path), bytes=path.stat().st_size) for path in paths]


def java_identity(path):
    rows = []
    for entry in fixed_entries(path, 'Java classpaths'):
        if entry.is_file():
            rows.append(dict(path=str(entry), sha256=sha256(entry)))
        elif entry.is_dir():
            rows.append(dict(path=str(entry), classes=[dict(path=str(child), sha256=sha256(child))
                                                       for child in class_files(entry.rglob('*.class'))]))
        else:
            raise RuntimeError(f'Missing Java classpath entry: {entry}')
    return rows


def runtime_identity(identity, directory):
    files = []
    for relative in RUNTIME_FILES:
        path = directory / relative
        if not path.is_file():
            raise RuntimeError(f'Missing runtime input: {identity}/{relative}')
        files.append(dict(name=relative, sha256=sha256(path), bytes=path.stat().st_size))
    return files


def run_launcher(case, config, env):
    save_json(case / 'host-arguments.json', config)
    launcher = case / 'launch.py'
    launcher.write_text(LAUNCHER, encoding='utf-8')
    stdout, stderr = case / 'stdout.log', case / 'stderr.log'
    start = time.perf_counter()
    # The native child inherits these OS handles from the bounded launcher.
    with stdout.open('wb') as out, stderr.open('wb') as err:
        process = subprocess.run([sys.executable, str(launcher)], cwd=REPO, env=env, stdout=out, stderr=err,
                                 creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    elapsed = time.perf_counter() - start
    # Retain both original streams; run.log groups them, not chronological order.
    guard = False
    with (case / 'run.log').open('wb') as combined:
        for path in (stdout, stderr):
            with path.open('rb') as source:
                shutil.copyfileobj(source, combined)
                source.seek(0)
                guard = guard or any(b'runtime compiler processes prohibited' in line.lower() for line in source)
    return process.returncode, elapsed, guard


def run_case(args, workload, output, identity, profile, level, runtime, classpath, runtime_files, fixture_classes):
    for file in fixture_classes:
        if sha256(Path(file['path'])) != file['sha256']:
            raise RuntimeError('Fixture class bytes changed between runs')
    for file in runtime_files:
        if sha256(runtime / file['name']) != file['sha256']:
            raise RuntimeError('Native runtime bytes changed between runs')
    tag = f'{identity}-{profile}-{level}-{workload.tag}'
    case = output / tag
    case.mkdir(parents=True, exist_ok=True)
    gpu = read_gpu_baseline('powerWatts')
    save_json(case / 'environment.json', dict(
        identity=identity, profile=profile, diagnostics=level,
        initialGpu=dict(known=gpu.known, percent=gpu.percent, hardware=gpu.hardware, absoluteComparisonAllowed=gpu.idle),
        runtime=runtime_files, classes=fixture_classes, timestampUtc=timestamp_utc(), **workload.fields()))
    if args.require_idle and not gpu.idle:
        raise RuntimeError(f'Initial GPU is busy or unknown; {tag} was not started')
    frames = args.ticks * args.frames_per_tick
    print(f'Streaming scene: {tag} meshes={args.meshes} sources={args.sources} logicalTicks={args.ticks} renderFrames={frames}', flush=True)
    application = [
        '--meshes', str(args.meshes), '--admission-batches', str(args.admission_batches),
        '--sources', str(args.sources), '--ticks', str(args.ticks), '--frames-per-tick', str(args.frames_per_tick),
        '--frames', str(frames), '--warmup-frames', str(args.warmup_frames), '--stationary-frames', str(args.stationary_frames),
        '--motion-profile', profile, '--texture-updates', 'true', '--texture-size', str(args.texture_size),
        '--deform-geometry', str(args.deform_geometry).lower(), '--diagnostics', level, *workload.fixture_arguments(case),
    ]
    config = dict(hostRunner=str(HOST), mainClass=MAIN_CLASS, applicationArguments=application,
                  runtimeDirectory=str(runtime), classpathFile=str(classpath), timeoutSeconds=args.timeout_seconds)
    env = dict(os.environ, RTR_RTXPT_BACKGROUND_WINDOW='1', RTR_RTXPT_REQUIRE_PRECOMPILED='1')
    if args.collect_gpu_timing:
        env.update(RTR_RTXPT_GPU_PROFILE=str(case / 'gpu-stages.csv'), RTR_RTXPT_GPU_TIMING='1', RTR_RTXPT_GPU_PROFILE_STRIDE='1')
    exit_code, elapsed, guard = run_launcher(case, config, env)
    result = read_result(case / 'result.json')
    run = dict(identity=identity, profile=profile, diagnostics=level, exitCode=exit_code, wallSeconds=elapsed,
               absoluteComparisonAllowed=gpu.idle, compilerGuardObserved=guard, result=result,
               **workload.assess(exit_code, result, gpu.idle, compiler_guard=guard), **workload.fields())
    return tag, run


def main():
    args = parse_args()
    workload = Workload.from_args(args, sources=args.sources, meshes=args.meshes,
                                  key_suffix=f'/deform={args.deform_geometry}/texture={args.texture_size}')
    classpath = full_path(args.classpath_file)
    output = full_path(args.output_directory)
    runtimes, classpaths = {}, {}
    if args.baseline_runtime_directory:
        runtimes['baseline'] = full_path(args.baseline_runtime_directory)
        classpaths['baseline'] = full_path(args.baseline_classpath_file) if args.baseline_classpath_file else classpath
    runtimes['current'] = full_path(args.runtime_directory)
    classpaths['current'] = classpath
    for identity, path in classpaths.items():
        if not path.is_file():
            raise RuntimeError(f'Missing fixed Java classpath: {identity}')
    classpath_strings = {key: str(value) for key, value in classpaths.items()}
    movement_frames = args.ticks * args.frames_per_tick
    if args.check_paths:
        print(json_text(dict(Runtimes={key: str(value) for key, value in runtimes.items()},
                             Classpaths=classpath_strings, Output=str(output), Host=str(HOST), Profiles=args.profiles,
                             Diagnostics=args.diagnostics, Meshes=args.meshes, Sources=args.sources, Ticks=args.ticks,
                             FramesPerTick=args.frames_per_tick, MovementFrames=movement_frames,
                             StationaryFrames=args.stationary_frames, JobLimitGiB=MEMORY_LIMIT_GIB,
                             Runs=len(runtimes) * len(args.profiles) * len(args.diagnostics), **workload.fields())))
        return
    environment_file = output / 'environment.json'
    if environment_file.exists():
        raise RuntimeError('Choose a fresh output directory; previous measurements are never overwritten')
    output.mkdir(parents=True, exist_ok=True)
    fixture_classes = fixture_identities(classpath)
    java = {identity: java_identity(path) for identity, path in classpaths.items()}
    runtime_files = {identity: runtime_identity(identity, path) for identity, path in runtimes.items()}
    save_json(environment_file, dict(
        schema='streaming-scene-performance-v1', timestampUtc=timestamp_utc(), testClasses=fixture_classes,
        java=java, classpathFiles=classpath_strings, runtime=runtime_files, profiles=args.profiles,
        diagnostics=args.diagnostics, runOrder=args.run_order, collectGpuTiming=args.collect_gpu_timing,
        meshes=args.meshes, admissionBatches=args.admission_batches, sources=args.sources, ticks=args.ticks,
        sceneTickHz=20, framesPerTick=args.frames_per_tick, **workload.fields(), movementFrames=movement_frames,
        warmupFrames=args.warmup_frames, stationaryFrames=args.stationary_frames, textureSize=args.texture_size,
        outputExtent=[2560, 1600], lightingExtent=[1280, 800], jobMemoryLimitGiB=MEMORY_LIMIT_GIB,
        javaMaximumHeapMiB=512, serialRuns=True, backgroundWindow=True, runtimeCompilationProhibited=True,
        baselineAndCurrentUseIdenticalClassBytes=not bool(args.baseline_classpath_file),
        baselineAndCurrentUseIdenticalFixtureBytes=True,
        measurement='public apply through fresh GPU-only output lease; wall time includes waits; not GPU busy time or application FPS'))
    report = PerformanceReport(output, workload.fields())
    runs = []
    identities = list(runtimes)
    if args.run_order == 'current-first':
        identities.reverse()
    for profile, level, identity in product(args.profiles, args.diagnostics, identities):
        tag, run = run_case(args, workload, output, identity, profile, level, runtimes[identity],
                            classpaths[identity], runtime_files[identity], fixture_classes)
        runs.append(run)
        save_json(output / 'runs.json', runs)
        if not run['success']:
            raise RuntimeError(f'Streaming scene failed: {tag}; inspect its run.log and result.json')
        report.record(run)
    report.finish()
    print(f'Streaming scene measurements complete: {output}')


if __name__ == '__main__':
    run_cli(main)
