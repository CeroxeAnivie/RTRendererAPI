"""Aggregate streaming fixture results without mixing run contracts or phases."""

import csv

from privacy import redact, redact_text

PHASES = ('initial', 'warmup', 'stationary', 'movement')
PRIMARY_METRICS = ('preparation_outside_timing', 'apply_wall', 'attributes_wall', 'submit_wall',
                   'apply_to_fresh_wall', 'diagnostic_poll_outside_timing', 'simulation_frame_wall')
NATIVE_GROUPS = ('native_boundary_inclusive_wall', 'native_boundary_self_wall', 'native_boundary_thread_cpu',
                 'native_boundary_self_cpu', 'native_frame_inclusive_wall', 'native_frame_self_wall',
                 'native_frame_thread_cpu', 'native_frame_self_cpu')
WORKLOAD_COLUMNS = ('workloadKey', 'sourceModel', 'staticSources', 'dynamicSources', 'flowPerFrame',
                    'materialCount', 'exportRaw', 'requireTarget')
RUN_COLUMNS = ('identity', 'profile', 'diagnostics', 'phase')


def write_csv(path, rows, columns):
    with path.open('w', encoding='utf-8', newline='') as stream:
        if rows:
            writer = csv.DictWriter(stream, (*columns, *WORKLOAD_COLUMNS), quoting=csv.QUOTE_ALL)
            writer.writeheader()
            writer.writerows(redact(row) for row in rows)


def partial_component_rate(phase):
    timings = [phase.get(name) or {} for name in ('preparation_outside_timing', 'apply_to_fresh_wall',
                                                 'diagnostic_poll_outside_timing')]
    samples = timings[1].get('samples') or 0
    if samples > 0 and all(timing.get('samples') == samples for timing in timings):
        total = sum(timing.get('mean_ms') or 0 for timing in timings)
        if total > 0:
            return 1000 / total
    return None


class PerformanceReport:
    def __init__(self, output, workload_fields):
        self.output = output
        self.workload_fields = workload_fields
        self.throughput = []
        self.latency = []
        self.resources = []

    def record(self, run):
        for name in PHASES:
            phase = (run['result'].get('phases') or {}).get(name)
            if phase is None:
                continue
            identity = {key: run[key] for key in RUN_COLUMNS if key != 'phase'} | {'phase': name}
            timing_identity = identity | {'absoluteComparisonAllowed': run['absoluteComparisonAllowed']}
            pipeline = phase.get('pipeline_frames_per_second')
            if pipeline is not None:
                self.throughput.append(dict(timing_identity, **self.workload_fields,
                    pipelineFramesPerSecond=pipeline, simulationFramesPerSecond=phase.get('simulation_frames_per_second'),
                    componentSumDerivedPartialFramesPerSecond=partial_component_rate(phase),
                    frames=phase.get('verified_fresh_frames'), targetCertified=name == 'movement' and run['targetCertified']))
            metrics = {key: phase.get(key) for key in PRIMARY_METRICS}
            for group in ('boundary_wall', *NATIVE_GROUPS):
                prefix = 'boundary' if group == 'boundary_wall' else group
                metrics.update((f'{prefix}.{key}', value) for key, value in (phase.get(group) or {}).items())
            for metric, values in metrics.items():
                for statistic in ('mean_ms', 'p95_ms', 'p99_ms', 'max_ms'):
                    value = (values or {}).get(statistic)
                    if value is not None:
                        self.latency.append(dict(timing_identity, **self.workload_fields, metric=metric,
                                                 statistic=statistic, valueMilliseconds=value, samples=values.get('samples')))
            resources = phase.get('resource_work') or {}
            if resources.get('available'):
                for key, values in (resources.get('counters') or {}).items():
                    self.resources.append(dict(identity, **self.workload_fields, counter=key,
                                               available=values.get('available') is not False,
                                               **{field: values.get(field) for field in ('begin', 'end', 'delta', 'reason')}))
            else:
                self.resources.append(dict(identity, **self.workload_fields, available=False, counter=None,
                                           begin=None, end=None, delta=None, reason=resources.get('reason')))
        write_csv(self.output / 'throughput.csv', self.throughput, (*RUN_COLUMNS, 'pipelineFramesPerSecond',
                  'simulationFramesPerSecond', 'componentSumDerivedPartialFramesPerSecond', 'frames',
                  'absoluteComparisonAllowed', 'targetCertified'))
        write_csv(self.output / 'latency.csv', self.latency, (*RUN_COLUMNS, 'metric', 'statistic',
                  'valueMilliseconds', 'samples', 'absoluteComparisonAllowed'))
        write_csv(self.output / 'resource-work.csv', self.resources, (*RUN_COLUMNS, 'available', 'counter',
                  'begin', 'end', 'delta', 'reason'))

    def comparisons(self):
        def compare(rows, extra_keys, metrics):
            keys = ('workloadKey', 'profile', 'diagnostics', 'phase', *extra_keys)
            baselines = {}
            for row in rows:
                if row['identity'] == 'baseline':
                    baselines.setdefault(tuple(row[key] for key in keys), row)
            for row in rows:
                if row['identity'] != 'current':
                    continue
                old = baselines.get(tuple(row[key] for key in keys))
                if old is None:
                    continue
                eligible = old['absoluteComparisonAllowed'] and row['absoluteComparisonAllowed']
                for field, metric, statistic in metrics(row):
                    previous, current = old[field], row[field]
                    if previous is None or current is None:
                        continue
                    yield dict(profile=row['profile'], diagnostics=row['diagnostics'], phase=row['phase'],
                               metric=metric, statistic=statistic, baseline=previous, current=current,
                               absoluteDifference=current - previous if eligible else None,
                               percentDifference=(current - previous) / previous * 100 if eligible and previous else None,
                               comparison=('single-sequential-pair' if eligible else
                                           'observations-only-initial-GPU-busy-or-unknown'), **self.workload_fields)
        yield from compare(self.throughput, (), lambda row: (
            ('pipelineFramesPerSecond', 'pipeline_frames_per_second', 'rate'),
            ('simulationFramesPerSecond', 'complete_simulation_frames_per_second', 'rate')))
        yield from compare(self.latency, ('metric', 'statistic'), lambda row: (
            ('valueMilliseconds', row['metric'], row['statistic']),))

    def finish(self):
        write_csv(self.output / 'comparison.csv', list(self.comparisons()), ('profile', 'diagnostics', 'phase',
                  'metric', 'statistic', 'baseline', 'current', 'absoluteDifference', 'percentDifference', 'comparison'))
        w = self.workload_fields
        lines = [
            '# Generic streaming scene measurements', '',
            f"Source model: {w['sourceModel']}; static/dynamic sources: {w['staticSources']}/{w['dynamicSources']}; "
            f"flow meshes/frame: {w['flowPerFrame']}; materials: {w['materialCount']}; raw export: {w['exportRaw']}. "
            'Models and declared flow/material contracts are never crossed when matching comparisons.', '',
            'Pipeline throughput is API apply-to-fresh-output wall throughput. Complete simulation throughput additionally '
            'includes preparation, diagnostics, phase counter queries and all loop work. Neither is application FPS or GPU '
            'busy time. Cold initialization and warmup remain separate.', '',
            '| Runtime | Profile | Diagnostics | Phase | Pipeline frames/s | Complete simulation frames/s | Fresh frames | Initial GPU permits comparison |',
            '| --- | --- | --- | --- | ---: | ---: | ---: | --- |',
        ]
        for row in self.throughput:
            if row['phase'] not in ('stationary', 'movement'):
                continue
            simulation = row['simulationFramesPerSecond']
            simulation = 'unavailable' if simulation is None else round(simulation, 3)
            lines.append(f"| {row['identity']} | {row['profile']} | {row['diagnostics']} | {row['phase']} | "
                         f"{round(row['pipelineFramesPerSecond'], 3)} | {simulation} | {row['frames']} | "
                         f"{row['absoluteComparisonAllowed']} |")
        lines.extend([
            '', 'latency.csv reports mean/P95/P99/max separately for every measured phase and public boundary stage. '
            'comparison.csv contains baseline/current values, absolute and percentage differences; busy or unknown initial '
            'GPU suppresses gain claims. OFF has no boundary-stage samples, not zero-cost stages.', '',
            'runs.json retains each full result, logical motion speed, path length, tick and frame counts, mesh entry/removal, '
            'pose changes, light deltas, and texture generation counts. Class bytes are fixed across runtimes. '
            'A sequential pair is not repeated ABBA evidence.',
            'The 180 Hz target requires both pipeline and complete simulation throughput. targetCertified also requires a '
            'successful fresh-output run and a known idle initial GPU; busy or unknown GPU runs can only observe rates, '
            'never certify the target.',
            'Native boundary groups retain per-event distributions. Native frame groups sum same-stage events by native '
            'sequence/revision before computing frame distributions, including measured zero-work frames. Inclusive and '
            'self timings stay separate; stages are never added together. componentSumDerivedPartialFramesPerSecond is a '
            'legacy-compatible derived sum of preparation/fresh/poll means, excludes other bookkeeping and cannot replace '
            'measured complete simulation throughput or supply a frame P95.',
        ])
        (self.output / 'summary.md').write_text(redact_text('\n'.join(lines)) + '\n', encoding='utf-8')
