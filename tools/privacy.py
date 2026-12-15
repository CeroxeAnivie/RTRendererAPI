"""Filter derived reports. Never rewrite executable inputs, raw traces or source files."""
import os
import re
import socket

# Match both native separators and escaped paths from JSON or stack traces.
_PATH = re.compile(r'''(?ix)(?<!\w)(?:[a-z]:[\\/]+|/(?:home|Users)/|\\\\[\w.-]+\\[\w.-]+\\)
                    [^\r\n"'`|,;<>]*''')
_PROFILE = re.compile(r'''(?ix)(?<!\w)(?:[a-z]:[\\/]+(?:Users|Engineering|local[^\x00-\x7f]+)[\\/]+|/(?:home|Users)/|\\\\[\w.-]+\\[\w.-]+\\)''')
_GPU = re.compile(r'(?i)\bGPU-[a-f0-9]{8}-(?:[a-f0-9]{4}-){3}[a-f0-9]{12}\b')
_SID = re.compile(r'(?i)\bS-1-5-21-(?:\d+-){2}\d+(?:-\d+)?\b')
_MAC = re.compile(r'(?i)\b[0-9a-f]{2}(?::[0-9a-f]{2}){5}\b')
_IP = re.compile(r'(?<![\w.])(?:(?:10|127)\.\d{1,3}|192\.168|172\.(?:1[6-9]|2\d|3[01]))(?:\.\d{1,3}){2}(?::\d+)?(?![\w.])')
_HOST = re.compile(r'(?i)(?<![\w@.-])' + re.escape(os.environ.get('COMPUTERNAME') or socket.gethostname()) + r'(?![\w@-])')
_FIELDS = {'gpuuuid', 'hostname', 'computername', 'machinename', 'macaddress', 'sid', 'userprofile'}


def private_fields(text):
    for field, pattern in (('profile path', _PROFILE), ('GPU identifier', _GPU), ('Windows SID', _SID),
                           ('MAC address', _MAC), ('machine name', _HOST)):
        if pattern.search(text):
            yield field
    # Local communication between the game and recorder uses the loopback interface.
    if any(not m[0].startswith('127.') for m in _IP.finditer(text)):
        yield 'private IP'


def redact_text(text):
    text = _PATH.sub('<local-path>', text)
    text = _HOST.sub('<machine>', text)
    text = _GPU.sub('<gpu-id>', text)
    text = _SID.sub('<windows-sid>', text)
    text = _MAC.sub('<mac>', text)
    return _IP.sub('<private-ip>', text)


def redact(value):
    if isinstance(value, dict):
        result = {}
        for key, item in value.items():
            if str(key).lower().replace('_', '').replace('-', '') in _FIELDS:
                continue
            label = redact(key)
            if label in result:
                raise ValueError('Redaction would merge distinct report keys')
            result[label] = redact(item)
        return result
    if isinstance(value, (list, tuple)):
        return [redact(item) for item in value]
    return redact_text(value) if isinstance(value, str) else value
