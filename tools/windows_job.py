"""Run a Windows command in a kill-on-close Job Object and record its outcome."""
import csv
import ctypes as C
from ctypes import wintypes as W
import datetime as dt
import json
import os
from pathlib import Path
import _winapi as win
import msvcrt

K = C.WinDLL('kernel32', use_last_error=True)
U = C.WinDLL('user32', use_last_error=True)
SIZE = C.c_size_t
PTR = C.c_void_p
P = C.POINTER


def bind(lib, name, result, *args):
    f = getattr(lib, name)
    f.restype, f.argtypes = result, args
    return f


class BasicLimits(C.Structure):
    _fields_ = [('process_time', C.c_int64), ('job_time', C.c_int64), ('flags', W.DWORD),
                ('minimum_ws', SIZE), ('maximum_ws', SIZE), ('active', W.DWORD),
                ('affinity', SIZE), ('priority', W.DWORD), ('scheduling', W.DWORD)]


class Limits(C.Structure):
    _fields_ = [('basic', BasicLimits), ('io', C.c_uint64 * 6), ('process_memory', SIZE),
                ('job_memory', SIZE), ('peak_process', SIZE), ('peak_job', SIZE)]


create_job = bind(K,'CreateJobObjectW', W.HANDLE, PTR,W.LPCWSTR)
set_job = bind(K,'SetInformationJobObject', W.BOOL,W.HANDLE,C.c_int,PTR,W.DWORD)
query_job = bind(K,'QueryInformationJobObject', W.BOOL,W.HANDLE,C.c_int,PTR,W.DWORD,P(W.DWORD))
assign = bind(K,'AssignProcessToJobObject',W.BOOL,W.HANDLE,W.HANDLE)
terminate = bind(K,'TerminateJobObject',W.BOOL,W.HANDLE,W.UINT)
resume = bind(K,'ResumeThread',W.DWORD,W.HANDLE)
close = bind(K,'CloseHandle',W.BOOL,W.HANDLE)
create_port = bind(K,'CreateIoCompletionPort',W.HANDLE,W.HANDLE,W.HANDLE,SIZE,W.DWORD)
queue = bind(K,'GetQueuedCompletionStatus',W.BOOL,W.HANDLE,P(W.DWORD),P(SIZE),P(PTR),W.DWORD)


def checked(value):
    if not value:
        raise C.WinError(C.get_last_error())
    return value


def memory_signal(port):
    event, key, data = W.DWORD(), SIZE(), PTR()
    hit = False
    while queue(port,C.byref(event),C.byref(key),C.byref(data),0):
        hit |= event.value == 10  # JOB_OBJECT_MSG_JOB_MEMORY_LIMIT
    if C.get_last_error() != 258:
        raise C.WinError(C.get_last_error())
    return hit


def member_ids(job):
    slots = 32
    while True:
        buf = C.create_string_buffer(8 + slots*C.sizeof(SIZE))
        if query_job(job,3,buf,C.sizeof(buf),None):
            count = W.DWORD.from_buffer(buf,4).value
            return list((SIZE*count).from_buffer(buf,8))
        if C.get_last_error()!=234:
            raise C.WinError(C.get_last_error())
        slots *= 2


def sample(job, writer, elapsed, peak):
    import psutil
    now=dt.datetime.now(dt.timezone.utc).isoformat()
    for pid in member_ids(job):
        try:
            p=psutil.Process(pid); mem=p.memory_full_info()
            writer.writerow((now,round(elapsed,4),pid,p.name(),mem.private,mem.rss,peak,getattr(mem,'uss','')))
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            continue


def write_json(path, doc):
    path=Path(path); path.parent.mkdir(parents=True,exist_ok=True)
    tmp=path.with_name(path.name+'.tmp'); tmp.write_text(json.dumps(doc,ensure_ascii=False,indent=2)+'\n',encoding='utf-8'); tmp.replace(path)
