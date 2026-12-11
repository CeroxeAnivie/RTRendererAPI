"""Isolated CPU application-patch/range checks; no JNI, device or window."""

import argparse

from native_scene_tools import REPO, checked_bounded_run, cpp_selftest, run_cli


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--compiler', default='cl.exe')
    parser.add_argument('--java-compiler', default='javac.exe')
    parser.add_argument('--java', default='java.exe')
    args = parser.parse_args()
    output = cpp_selftest(args.compiler, 'native-application-selftest',
                          'rtxpt_native_application_ranges_selftest.cpp', 'ranges', 'Application range')
    package = 'java/top/ceroxe/rt/renderer/api'
    source = REPO / 'renderer-api/src'
    record = source / 'main' / package / 'NativeLightingApplicationPatch.java'
    test = source / 'test' / package / 'NativeLightingApplicationPatchSelfTest.java'
    checked_bounded_run('Application patch compile', args.java_compiler,
                        ['-encoding', 'UTF-8', '-d', output, record, test])
    checked_bounded_run('Application patch selftest', args.java,
                        ['-Xmx128m', '-cp', output,
                         'top.ceroxe.rt.renderer.api.NativeLightingApplicationPatchSelfTest'])


if __name__ == '__main__':
    run_cli(main)
