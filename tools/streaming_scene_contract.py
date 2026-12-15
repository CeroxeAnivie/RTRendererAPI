"""Shared workload contract and input/output utilities for the streaming fixture."""

import argparse
from dataclasses import dataclass
from datetime import datetime, timezone
import hashlib
import json
import shutil
import subprocess
import time

from privacy import redact

MAIN_CLASS = 'top.ceroxe.rt.renderer.rtxpt.RtxptStreamingWorkload'
PACKAGE = 'top/ceroxe/rt/renderer/rtxpt'
CLASS_PATTERN = 'RtxptStreamingWorkload*.class'
GPU_SAMPLE_COUNT = 3
GPU_IDLE_PERCENT = 10


def ranged_int(low, high):
    def parse(value):
        number = int(value)
        if not low <= number <= high:
            raise argparse.ArgumentTypeError(f'expected an integer from {low} to {high}')
        return number
    return parse


def add_workload_arguments(parser):
    parser.add_argument('--source-model', type=str.lower, choices=['physical-sum', 'finite-channel-max'], default='physical-sum')
    parser.add_argument('--static-sources', type=ranged_int(-1, 262144), default=-1)
    parser.add_argument('--flow-per-frame', type=ranged_int(0, 65535), default=0)
    parser.add_argument('--material-count', type=ranged_int(2, 256), default=2)
    parser.add_argument('--export-raw', action='store_true')
    parser.add_argument('--require-target', action='store_true')


@dataclass(frozen=True)
class Workload:
    source_model: str
    static_sources: int
    dynamic_sources: int
    flow_per_frame: int
    material_count: int
    export_raw: bool
    require_target: bool
    key_suffix: str = ''

    @classmethod
    def from_args(cls, args, *, sources, meshes, key_suffix=''):
        static = args.static_sources
        if args.source_model == 'physical-sum':
            if static != -1:
                raise ValueError('StaticSources requires finite-channel-max')
            static = 0
        elif static == -1:
            static = max(0, sources - 150)
        if static > sources or args.flow_per_frame >= meshes:
            raise ValueError(f'StaticSources must not exceed {sources} and FlowPerFrame must be smaller than {meshes}')
        return cls(args.source_model, static, sources - static, args.flow_per_frame,
                   args.material_count, args.export_raw, args.require_target, key_suffix)

    @property
    def key(self):
        return (f'{self.source_model}/static={self.static_sources}/dynamic={self.dynamic_sources}'
                f'/flow={self.flow_per_frame}/materials={self.material_count}/raw={int(self.export_raw)}{self.key_suffix}')

    @property
    def tag(self):
        return (f'{self.source_model}-s{self.static_sources}-d{self.dynamic_sources}'
                f'-flow{self.flow_per_frame}-mat{self.material_count}-raw{int(self.export_raw)}')

    def fields(self):
        return dict(workloadKey=self.key, sourceModel=self.source_model, staticSources=self.static_sources,
                    dynamicSources=self.dynamic_sources, flowPerFrame=self.flow_per_frame,
                    materialCount=self.material_count, exportRaw=self.export_raw, requireTarget=self.require_target)

    def fixture_arguments(self, output):
        args = ['--source-model', self.source_model, '--flow-per-frame', str(self.flow_per_frame),
                '--material-count', str(self.material_count), '--export-raw', str(self.export_raw).lower(),
                '--require-target', str(self.require_target).lower(), '--output', str(output)]
        if self.source_model == 'finite-channel-max':
            args += ['--static-sources', str(self.static_sources)]
        return args

    def assess(self, exit_code, result, idle, *, compiler_guard=True):
        configuration = result.get('configuration') or {} if result is not None else {}
        matches = result is not None and result.get('source_model') == self.source_model and all(
            configuration.get(key) == value for key, value in (
                ('static_sources', self.static_sources), ('flow_meshes_per_frame', self.flow_per_frame),
                ('authored_material_count', self.material_count), ('export_raw', self.export_raw),
                ('require_target', self.require_target)))
        execution = exit_code == 0 and matches and bool(result.get('success')) and compiler_guard
        rates = result is not None and all(result.get(key) is True for key in (
            'meets_target_pipeline_rate', 'meets_target_simulation_rate'))
        certified = execution and rates and idle
        return dict(requestedContractMatches=matches, executionSuccess=execution,
                    targetRatesObserved=rates, targetCertified=certified,
                    targetQualification=('known-idle-initial-GPU' if idle else
                                         'observation-only-initial-GPU-busy-or-unknown'),
                    success=execution and (not self.require_target or certified))


def timestamp_utc():
    return datetime.now(timezone.utc).isoformat(timespec='microseconds').replace('+00:00', '0Z')


def json_text(value):
    return json.dumps(value, ensure_ascii=False, indent=2)


def save_json(path, value):
    # Launch arguments are executable input; public reports must not expose local paths.
    if path.name != 'host-arguments.json':
        value = redact(value)
    path.write_text(json_text(value) + '\n', encoding='utf-8')


def read_result(path):
    return json.loads(path.read_text(encoding='utf-8-sig')) if path.is_file() else None


def sha256(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


@dataclass
class GpuBaseline:
    percent: list
    hardware: list

    @property
    def known(self):
        return len(self.percent) == GPU_SAMPLE_COUNT

    @property
    def peak(self):
        return max(self.percent) if self.known else None

    @property
    def idle(self):
        return self.known and self.peak <= GPU_IDLE_PERCENT


def read_gpu_baseline(power_field):
    reading = GpuBaseline([], [])
    smi = shutil.which('nvidia-smi.exe')
    if smi is None:
        return reading
    for index in range(GPU_SAMPLE_COUNT):
        try:
            process = subprocess.run([smi, '--query-gpu=name,driver_version,pstate,utilization.gpu,clocks.gr,clocks.mem,power.draw',
                                      '--format=csv,noheader,nounits'], capture_output=True, text=True,
                                     encoding='utf-8', errors='replace', timeout=5)
            rows = process.stdout.splitlines()
            if process.returncode == 0 and len(rows) == 1:
                name, driver, pstate, utilization, graphics, memory, power = map(str.strip, rows[0].split(','))
                reading.percent.append(float(utilization))
                reading.hardware.append(dict(name=name, driver=driver, pstate=pstate,
                                             graphicsClockMHz=graphics, memoryClockMHz=memory, **{power_field: power}))
        except (OSError, subprocess.TimeoutExpired, ValueError):
            pass  # Missing/unsupported readings cannot certify an idle GPU.
        if index + 1 < GPU_SAMPLE_COUNT:
            time.sleep(0.2)
    return reading
