"""Stage Maven artifacts and check the independent consumer without starting the GPU."""
import argparse
from pathlib import Path
import sys

from invoke_bounded_build import REPOSITORY, configure_utf8, run_bounded


def main():
    configure_utf8()
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--repository', type=Path, help='Check an existing Maven repository instead of staging current sources')
    parser.add_argument('--offline', action='store_true', help='Use only cached Gradle dependencies')
    args = parser.parse_args()
    properties = (REPOSITORY / 'gradle.properties').read_text(encoding='utf-8').splitlines()
    version = next((line.partition('=')[2].strip() for line in properties if line.startswith('project_version=')), '')
    if not version:
        parser.error('Missing project_version in gradle.properties')
    wrapper = REPOSITORY / 'gradlew.bat'
    flags = ['--no-daemon', '--no-parallel', '--max-workers=1', '--console=plain']
    if args.offline:
        flags.append('--offline')
    repository = args.repository
    if repository is None:
        status = run_bounded(wrapper, ['publishAllToLocalStagingRepository', *flags])
        if status:
            return status
        repository = REPOSITORY / 'build' / 'repository'
    if not repository.is_dir():
        parser.error(f'Maven repository not found: {repository.resolve()}')
    return run_bounded(wrapper, ['-p', 'gradle/published-consumer-smoke', 'check',
                                 f'-PrendererVersion={version}', f'-PstagingRepository={repository.resolve().as_uri()}', *flags])


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (OSError, ValueError, RuntimeError) as exc:
        print(f'Published consumer: {exc}', file=sys.stderr)
        raise SystemExit(1) from None
