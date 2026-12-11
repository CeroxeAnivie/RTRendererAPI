"""Run commands in a Windows Job Object with memory telemetry and timeout handling."""

import argparse
import csv
import ctypes as C
from ctypes import wintypes as W
from contextlib import ExitStack
import datetime as dt
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
from uuid import uuid4

import windows_job as job_api

REPOSITORY = Path(__file__).resolve().parents[1]
WAIT_TIMEOUT = 258
BYTES_PER_GB = 10**9
HOST_RESERVE_GB = 0.5


class StartupInfo(C.Structure):
    _fields_ = [('size', W.DWORD), ('reserved', W.LPWSTR), ('desktop', W.LPWSTR), ('title', W.LPWSTR),
                *[(name, W.DWORD) for name in ('x', 'y', 'width', 'height', 'xchars', 'ychars', 'fill', 'flags')],
                ('show', W.WORD), ('reserved_bytes', W.WORD), ('reserved_data', C.c_void_p),
                ('stdin', W.HANDLE), ('stdout', W.HANDLE), ('stderr', W.HANDLE)]


class ProcessInfo(C.Structure):
    _fields_ = [('process', W.HANDLE), ('thread', W.HANDLE), ('pid', W.DWORD), ('tid', W.DWORD)]


_create_process = job_api.bind(job_api.K, 'CreateProcessW', W.BOOL, W.LPCWSTR, W.LPWSTR, C.c_void_p,
                               C.c_void_p, W.BOOL, W.DWORD, C.c_void_p, W.LPCWSTR,
                               C.POINTER(StartupInfo), C.POINTER(ProcessInfo))
_create_desktop = job_api.bind(job_api.U, 'CreateDesktopW', W.HANDLE, W.LPCWSTR, W.LPCWSTR,
                               C.c_void_p, W.DWORD, W.DWORD, C.c_void_p)
_close_desktop = job_api.bind(job_api.U, 'CloseDesktop', W.BOOL, W.HANDLE)
_get_std_handle = job_api.bind(job_api.K, 'GetStdHandle', W.HANDLE, W.DWORD)


def full_path(path, base=REPOSITORY):
    return Path(os.path.abspath(Path(base) / Path(path)))


def resolve_executable(file_path, directory):
    name = os.fspath(file_path)
    if os.path.isabs(name) or '/' in name or '\\' in name:
        candidate = full_path(name, directory)
        if candidate.is_file():
            return candidate
    executable = shutil.which(name)
    if not executable:
        raise FileNotFoundError(f'Executable is missing: {name}')
    return Path(os.path.abspath(executable))


def process_command(executable, arguments, env):
    executable, arguments = Path(executable), list(map(str, arguments))
    if executable.suffix.lower() == '.bat':
        if executable.name.casefold() != 'gradlew.bat':
            raise ValueError(f'Unsupported batch command: {executable}')
        # Run Gradle's standard Java wrapper directly. Its application name and
        # wrapper JAR are the only behavior supplied by the checked-in batch file.
        java = (env or os.environ).get('JAVA_HOME')
        java = Path(java) / 'bin' / 'java.exe' if java else Path(shutil.which('java.exe') or '')
        if not java.is_file():
            raise ValueError('Gradle requires JAVA_HOME or java.exe on PATH')
        wrapper = executable.parent / 'gradle' / 'wrapper' / 'gradle-wrapper.jar'
        if not wrapper.is_file():
            raise FileNotFoundError(f'Gradle wrapper is missing: {wrapper}')
        application = java
        arguments = ['-Xmx64m', '-Xms64m', f'-Dorg.gradle.appname={executable.stem}', '-jar', str(wrapper), *arguments]
    else:
        application = executable
    return application, [str(application), *arguments]


def child_environment(env):
    if env is None:
        return None
    return C.create_unicode_buffer('\0'.join(f'{key}={value}' for key, value in sorted(env.items(), key=lambda item: item[0].upper())) + '\0')


def launch_process(stack, executable, arguments, directory, env, desktop, job):
    application, argv = process_command(executable, arguments, env)
    startup = StartupInfo()
    startup.size = C.sizeof(startup)
    if desktop:
        startup.desktop = f'RtrBackground_{uuid4().hex}'
        handle = job_api.checked(_create_desktop(startup.desktop, None, None, 0, 0x01ff, None))
        stack.callback(_close_desktop, handle)
        print(f'Bounded build background desktop: {startup.desktop}; no desktop switch', flush=True)

    win = job_api.win
    current = win.GetCurrentProcess()
    with ExitStack() as handles:
        for field, kind, mode in (('stdin', -10, 'rb'), ('stdout', -11, 'wb'), ('stderr', -12, 'wb')):
            source = _get_std_handle(kind)
            if not source or source == C.c_void_p(-1).value:
                stream = handles.enter_context(open(os.devnull, mode))
                source = job_api.msvcrt.get_osfhandle(stream.fileno())
            duplicate = job_api.checked(win.DuplicateHandle(current, source, current, 0, True, win.DUPLICATE_SAME_ACCESS))
            handles.callback(job_api.close, duplicate)
            setattr(startup, field, duplicate)
        startup.flags = subprocess.STARTF_USESTDHANDLES
        process = ProcessInfo()
        command = C.create_unicode_buffer(subprocess.list2cmdline(argv))
        flags = 0x08000000 | 0x00000004 | 0x00000400  # CREATE_NO_WINDOW | CREATE_SUSPENDED | UNICODE_ENVIRONMENT
        job_api.checked(_create_process(str(application), command, None, None, True, flags,
                                         child_environment(env), str(directory), C.byref(startup), C.byref(process)))
    stack.callback(job_api.close, process.process)
    stack.callback(job_api.close, process.thread)
    try:
        job_api.checked(job_api.assign(job, process.process))
    except Exception:
        win.TerminateProcess(process.process, 1)
        raise
    return process


def _run(executable, arguments, directory, env, memory_limit_gb, memory_log, timeout, background_desktop):
    with ExitStack() as stack:
        port = job_api.checked(job_api.create_port(W.HANDLE(-1), None, 0, 1))
        stack.callback(job_api.close, port)
        job = job_api.checked(job_api.create_job(None, None))
        stack.callback(job_api.close, job)
        limits = job_api.Limits()
        limits.basic.flags = 0x2000  # KILL_ON_JOB_CLOSE
        if memory_limit_gb:
            limits.basic.flags |= 0x200  # JOB_MEMORY
            limits.job_memory = int((memory_limit_gb - HOST_RESERVE_GB) * BYTES_PER_GB)
        job_api.checked(job_api.set_job(job, 9, C.byref(limits), C.sizeof(limits)))
        association = (W.HANDLE * 2)(job, port)
        job_api.checked(job_api.set_job(job, 7, association, C.sizeof(association)))
        writer = None
        if memory_log:
            stream = stack.enter_context(memory_log.open('w', encoding='utf-8', newline=''))
            writer = csv.writer(stream)
            writer.writerow(('utc', 'elapsed_seconds', 'process_id', 'name', 'private_bytes', 'working_set_bytes',
                             'job_peak_commit_bytes', 'private_working_set_bytes'))
        process = launch_process(stack, executable, arguments, directory, env, background_desktop, job)
        if memory_limit_gb:
            print(f'Bounded build: process-tree native/heap commit cap={memory_limit_gb - HOST_RESERVE_GB:.1f} GB; host reserve=0.5 GB')
        else:
            print('Process-tree memory cap=none; memory sampling remains active when a log path is supplied.')
        print(f'Bounded build root PID={process.pid}', flush=True)
        if job_api.resume(process.thread) == 0xffffffff:
            raise C.WinError(C.get_last_error())
        start, timed_out, notified = time.monotonic(), False, False
        while True:
            state = job_api.win.WaitForSingleObject(process.process, 250 if writer else 1000)
            if state not in (0, WAIT_TIMEOUT):
                raise OSError(f'Unexpected process wait: {state}')
            elapsed = time.monotonic() - start
            if timeout and elapsed >= timeout and state == WAIT_TIMEOUT:
                timed_out = True
                print(f'Process-tree timeout after {timeout}s; stopping owned processes.', file=sys.stderr, flush=True)
                job_api.checked(job_api.terminate(job, 124))
                if job_api.win.WaitForSingleObject(process.process, 5000) != 0:
                    raise RuntimeError('Timed-out process did not exit after job termination')
            notified |= job_api.memory_signal(port)
            job_api.checked(job_api.query_job(job, 9, C.byref(limits), C.sizeof(limits), None))
            if writer:
                job_api.sample(job, writer, elapsed, limits.peak_job)
                stream.flush()
            if timed_out or state == 0:
                break
        elapsed = time.monotonic() - start
        raw_exit = job_api.win.GetExitCodeProcess(process.process)
        result = dict(ExitCode=C.c_int32(raw_exit).value, ExitCodeHex=f'0x{raw_exit:08X}', RootProcessId=process.pid,
                      TimedOut=timed_out, JobMemoryLimitNotification=notified, JobCommitLimitBytes=limits.job_memory,
                      PeakJobCommitBytes=limits.peak_job, ElapsedSeconds=elapsed)
        print(f"Bounded build peak process-tree commit: {limits.peak_job / BYTES_PER_GB:.3f} GB; exit={result['ExitCode']} "
              f"({result['ExitCodeHex']}); memoryLimitNotification={notified}")
        accounting = (C.c_byte * 48)()
        if job_api.query_job(job, 1, accounting, C.sizeof(accounting), None):
            values = C.cast(accounting, C.POINTER(C.c_int64 * 4)).contents
            cpu_seconds = sum(values[:2]) / 1e7
            print(f'Bounded build timing: wall={elapsed:.3f}s; tree CPU={cpu_seconds:.3f}s; average busy cores={cpu_seconds / max(elapsed, 0.001):.2f}')
        return result


def run_bounded(file_path, arguments=(), *, working_directory=None, memory_limit_gb=10, memory_log_path=None,
                result_log_path=None, background_desktop=False, timeout_seconds=0, check_paths=False, env=None):
    if not math.isfinite(memory_limit_gb) or not (memory_limit_gb == 0 or 1 <= memory_limit_gb <= 1024):
        raise ValueError('Memory limit must be 0 (unlimited) or 1..1024 GB')
    if not 0 <= timeout_seconds <= 86400:
        raise ValueError('Timeout must be 0..86400 seconds')
    directory = full_path(working_directory or REPOSITORY)
    if not directory.is_dir():
        raise ValueError(f'The build working directory does not exist: {directory}')
    executable = resolve_executable(file_path, directory)
    memory_log = full_path(memory_log_path, directory) if memory_log_path else None
    result_log = full_path(result_log_path, directory) if result_log_path else None
    if check_paths:
        return dict(Repository=str(REPOSITORY), Executable=str(executable), WorkingDirectory=str(directory),
                    MemoryLimitGB=memory_limit_gb, BackgroundDesktop=background_desktop, TimeoutSeconds=timeout_seconds,
                    MemoryLogPath=str(memory_log) if memory_log else '', ResultLogPath=str(result_log) if result_log else '')
    if memory_log and memory_log == result_log:
        raise ValueError('The memory and process result logs must use different paths')
    for path in (memory_log, result_log):
        if path:
            path.parent.mkdir(parents=True, exist_ok=True)
    try:
        result = _run(executable, arguments, directory, env, memory_limit_gb, memory_log, timeout_seconds, background_desktop)
    except Exception as exc:
        if result_log:
            job_api.write_json(result_log, dict(Schema=1, Status='launcherError', Error=str(exc)))
        raise
    status = 'timeout' if result['TimedOut'] else 'processFailed' if result['ExitCode'] else 'completed'
    if result_log:
        job_api.write_json(result_log, dict(Schema=1, Status=status, Process=result))
    return result['ExitCode']


def configure_utf8():
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding='utf-8', errors='backslashreplace')
    os.environ['PYTHONUTF8'] = '1'
    os.environ['PYTHONIOENCODING'] = 'utf-8'


def main():
    configure_utf8()
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--file-path', required=True)
    parser.add_argument('--working-directory')
    parser.add_argument('--memory-limit-gb', type=float, default=10)
    parser.add_argument('--memory-log-path')
    parser.add_argument('--result-log-path')
    parser.add_argument('--background-desktop', action='store_true')
    parser.add_argument('--timeout-seconds', type=int, default=0)
    parser.add_argument('--check-paths', action='store_true')
    parser.add_argument('--argument-list', nargs=argparse.REMAINDER, default=[])
    options = vars(parser.parse_args())
    arguments = options.pop('argument_list')
    try:
        result = run_bounded(arguments=arguments, **options)
        if options['check_paths']:
            print(json.dumps(result, ensure_ascii=False, indent=2))
            return 0
        return result
    except (ValueError, RuntimeError, OSError) as exc:
        print(f'Bounded build: {exc}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
