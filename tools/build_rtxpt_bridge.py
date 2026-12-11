"""Build the external API adapter against the verified RTXPT release."""

import argparse
import json
import subprocess
import sys

from build_rtxpt_upstream import DEFAULT_BUILD_ROOT, DEFAULT_SDK_ROOT, build_rtxpt_upstream


BRIDGE_TARGETS = ('rtrenderer_rtxpt', 'rtrenderer_jvm_host')


def build_rtxpt_bridge(sdk_root=DEFAULT_SDK_ROOT, build_root=DEFAULT_BUILD_ROOT, cmake_executable='',
                       memory_limit_gb=10, configure_only=False, check_paths=False):
    """Build both bridge targets using the upstream build and integration audit."""
    return build_rtxpt_upstream(sdk_root=sdk_root, build_root=build_root, cmake_executable=cmake_executable,
                                memory_limit_gb=memory_limit_gb, target=BRIDGE_TARGETS, with_bridge=True,
                                configure_only=configure_only, check_paths=check_paths)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--sdk-root', default=DEFAULT_SDK_ROOT)
    parser.add_argument('--build-root', default=DEFAULT_BUILD_ROOT)
    parser.add_argument('--cmake-executable', default='')
    parser.add_argument('--memory-limit-gb', type=float, default=10)
    parser.add_argument('--configure-only', action='store_true')
    parser.add_argument('--check-paths', action='store_true')
    args = parser.parse_args(argv)
    try:
        result = build_rtxpt_bridge(**vars(args))
        if result is not None:
            print(json.dumps(result, indent=2, ensure_ascii=False))
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f'error: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
