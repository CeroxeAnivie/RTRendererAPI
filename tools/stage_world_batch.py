"""Assemble isolated v5 reference and scheduled runtime trees. Never run the game."""
import hashlib
import json
import shutil
import struct
from itertools import product
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'build'
MC = ROOT.parents[1] / 'Lumina-Engine/build/v5'
SHADERS = Path('bin/AdapterShaders/app/ProcessingPasses')
BATCH = ('RtrWorldAligned', 'RtrWorldTile16', 'RtrWorldTile32', 'RtrWorldPackedLighting')
WORKERS = ('RtrWorldClassify', 'RtrWorldOrdinary', 'RtrWorldLayered')
PAGES = WORKERS + ('RtrWorldAdaptive', 'RtrWorldStream')


def require(ok, why):
    if not ok:
        raise ValueError(why)


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def programs(file):
    data = file.read_bytes()
    require(data[:4] == b'NVSP', file)
    pos = 4
    keys = []
    while pos < len(data):
        n, size = struct.unpack_from('<II', data, pos)
        pos += 8
        key = data[pos:pos+n].decode('ascii')
        pos += n
        code = data[pos:pos+size]
        require(code[:4] == b'DXBC' and len(code) == size == struct.unpack_from('<I', code, 24)[0], file)
        require(key not in keys, key)
        keys.append(key)
        pos += size
    names = ['RTR_OPTICAL_SINGLE_CHANNEL_GROUP', 'RTR_SCHEDULE_LEDGER']
    if file.stem in WORKERS:
        names.insert(1, 'RTR_PAGE_THREADS')
    elif file.stem in BATCH and file.stem != 'RtrWorldPackedLighting':
        names.append('RTR_WORLD_PLAIN')
    domains = [('64','128','256') if key == 'RTR_PAGE_THREADS' else '01' for key in names]
    expected = {' '.join(f'{k}={v}' for k, v in zip(names, values)) for values in product(*domains)}
    require(set(keys) == expected, (file, keys, expected))
    return sorted(keys)


def stage():
    archive = BUILD / 'v5-before-receiver-1230'
    source = BUILD / 'v5-prepared'
    compiled = BUILD / 'upstream-rtxpt/runtime/rtxpt_v.1.9.0_binaries'
    out = BUILD / 'v5-world-pages'
    baseline = [json.loads((MC / name / 'meta.json').read_text('utf8')) for name in ('x1detailAuditFocusAC73', 'x3detailAuditFocusAC71')]
    expected = baseline[0]['runtime_files']
    require(expected == baseline[1]['runtime_files'], 'historical baseline mismatch')
    require(sha(archive/'locked.jar') == baseline[0]['jar'] == baseline[1]['jar'], 'session jar')
    variants = {name: programs(compiled/SHADERS/(name+'.bin')) for name in BATCH + PAGES}
    # Use the frozen bytes for every unchanged file, not the contents of a
    # later game's driver-generated dynamic shader cache.
    files = {}
    for rel, digest in expected.items():
        require(not Path(rel).is_absolute() and '..' not in Path(rel).parts, rel)
        for f in (archive/Path(rel).name, source/rel):
            if f.is_file() and sha(f) == digest:
                files[rel] = f
                break
        require(rel in files, rel)
    candidate = dict(files)
    candidate['bin/rtrenderer_rtxpt.dll'] = compiled/'bin/rtrenderer_rtxpt.dll'
    for name in BATCH + PAGES:
        rel = (SHADERS/(name+'.bin')).as_posix()
        candidate[rel] = compiled/rel
    for rel in candidate:
        path = Path(rel)
        if path.parent != SHADERS or not ('World' in path.stem or path.stem.startswith(('RtrTrial','RtrAuditFlux'))):
            continue
        digest = json.loads((BUILD/'adapter-shader-signatures'/(path.stem+'.json')).read_text('utf8'))['Output']
        require(sha(compiled/path) == digest, rel)
        candidate[rel] = compiled/path
    receipt = {'variants': variants, 'jar': baseline[0]['jar'], 'runs': {}}
    for label, tree in [('historical-A', files), ('candidate', candidate)]:
        folder = out / label
        for rel, f in tree.items():
            dest = folder / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            if not dest.exists() or sha(dest) != sha(f):
                shutil.copyfile(f, dest)
        manifest = {p.relative_to(folder).as_posix(): sha(p) for p in folder.rglob('*') if p.is_file()}
        require(manifest == (expected if label == 'historical-A' else {k: sha(v) for k,v in tree.items()}), label)
        receipt['runs'][label] = manifest
    shutil.copyfile(archive/'locked.jar', out/'locked.jar')
    (out/'packages.json').write_text(json.dumps(receipt, indent=2, sort_keys=True)+'\n', 'utf8')
    print('Historical reference and candidate:', len(files), len(candidate), 'files; variants:', sum(map(len, variants.values())))


if __name__ == '__main__':
    stage()
