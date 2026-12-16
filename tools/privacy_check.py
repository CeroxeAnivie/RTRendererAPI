"""Check Git objects without modifying the working tree or the index."""
import argparse
import subprocess
import sys

from privacy import private_fields, redact_text


def git(*args):
    return subprocess.check_output(['git', *args])


def staged():
    changed = set(git('diff', '--cached', '--diff-filter=ACMRT', '--name-only', '-z').split(b'\0'))
    for entry in git('ls-files', '--stage', '-z').split(b'\0'):
        meta, _, name = entry.partition(b'\t')
        if name and name in changed and not meta.startswith(b'160000 '):
            yield meta.split()[1], name


def history(revisions):
    for line in git('rev-list', '--objects', *revisions).splitlines():
        oid, _, name = line.partition(b' ')
        yield oid, name


def outgoing():
    for line in sys.stdin.buffer:
        _, local, _, remote = line.split()
        if local.strip(b'0'):
            # Include the entire ancestry of new refs, including restored old tags.
            revisions = [local.decode('ascii')]
            if remote.strip(b'0') and subprocess.run(['git', 'cat-file', '-e', remote.decode('ascii')],
                                                     stderr=subprocess.DEVNULL).returncode == 0:
                revisions.append('^' + remote.decode('ascii'))
            yield from history(revisions)


def check(records):
    seen = set()
    failures = 0
    with subprocess.Popen(['git', 'cat-file', '--batch'], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as batch:
        try:
            for oid, raw_name in records:
                name = raw_name.decode('utf-8', 'replace')
                private = name.startswith(('validation/', 'docs/quality/', '.local-experiments/')) or (
                    name.lower().endswith(('.jfr', '.hprof', '.dmp', '.etl', '.log')) or
                    name.rsplit('/', 1)[-1].lower() in ('host-arguments.json', 'launch.json'))
                if oid in seen and not private:
                    continue
                seen.add(oid)
                batch.stdin.write(oid + b'\n')
                batch.stdin.flush()
                actual, kind, size = batch.stdout.readline().split()
                data = batch.stdout.read(int(size))
                if actual != oid or batch.stdout.read(1) != b'\n':
                    raise RuntimeError('Incomplete Git object')
                if kind == b'tree':
                    continue
                if private and data:
                    print(f'{oid[:10].decode()} private capture or launch input', file=sys.stderr)
                    failures += 1
                    continue
                if kind in (b'commit', b'tag'):
                    data = data.partition(b'\n\n')[2]
                if data.startswith((b'\xff\xfe', b'\xfe\xff')):
                    text = data.decode('utf-16', 'replace')
                elif b'\0' in data[:1024]:
                    continue
                else:
                    text = data.decode('utf-8-sig', 'replace')
                issues = list(private_fields(name + '\n' + text))
                if issues:
                    label = redact_text(name) or kind.decode()
                    print(f'{oid[:10].decode()} {label} contains {", ".join(issues)}', file=sys.stderr)
                    failures += 1
        finally:
            batch.stdin.close()
    if batch.returncode:
        raise RuntimeError('Git object scan failed')
    if failures:
        print(f'Privacy check blocked {failures} item(s). Keep raw evidence outside Git.', file=sys.stderr)
    return int(bool(failures))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    for option in ('staged', 'all-history', 'pre-push'):
        group.add_argument('--' + option, action='store_true')
    args = parser.parse_args()
    records = staged() if args.staged else outgoing() if args.pre_push else history(['--branches', '--tags'])
    raise SystemExit(check(records))
