"""CPU-only check of original packed-table slicing; no native device or network."""

import argparse

from native_scene_tools import cpp_selftest, full_path, run_cli


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--compiler', default='cl.exe')
    parser.add_argument('--sdk-root', default='build/upstream-rtxpt/source')
    args = parser.parse_args()
    include = full_path(args.sdk_root) / 'External/Donut/nvrhi/include'
    if not (include / 'nvrhi/nvrhi.h').is_file():
        raise RuntimeError('Verified RTXPT/NVRHI export is required')
    cpp_selftest(args.compiler, 'scene-table-upload-selftest',
                 'rtxpt_scene_table_upload_selftest.cpp', 'scene-table-upload',
                 'Scene-table upload', include=include)


if __name__ == '__main__':
    run_cli(main)
