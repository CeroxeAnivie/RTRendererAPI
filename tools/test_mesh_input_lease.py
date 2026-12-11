"""CPU-only canonical input ownership check; no native device or network."""

import argparse

from native_scene_tools import cpp_selftest, run_cli


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--compiler', default='cl.exe')
    args = parser.parse_args()
    cpp_selftest(args.compiler, 'mesh-input-lease-selftest',
                 'rtxpt_mesh_input_lease_selftest.cpp', 'mesh-input-lease', 'Mesh-input lease')


if __name__ == '__main__':
    run_cli(main)
