#!/usr/bin/env python3
# Copyright (C) 2026 HiHope Open Source Organization .
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Run battery host tests without a board or a running HDF service."""
import argparse
import html
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET

HERE = Path(__file__).resolve().parent
MODEL = HERE.parents[1]
FRAMEWORK = MODEL.parents[1]
HDF = FRAMEWORK.parent
ROOT = HDF.parents[1]
SCRIPTS = {
    'examples': MODEL / 'examples/run.py',
    'management': HERE / 'run_management.py',
    'charger': HERE / 'run_sc8960x.py',
    'transport': HERE / 'run_transport.py',
}
FIXTURE_MODULES = ('config', 'manager', 'mock', 'protocol', 'scapi')
NATIVE = ('algorithm', 'fgu', 'devices', *FIXTURE_MODULES)
TEST_ENV = {**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0', 'UBSAN_OPTIONS': 'halt_on_error=1'}


def build_native(work, selected):
    """Build the real drivers and framework once, with HCBs for the selected modules."""
    api = HDF / 'interfaces/inner_api'
    utils = FRAMEWORK / 'utils/src'
    charger = MODEL / 'driver/charger/sc8960x-charger'
    includes = [
        MODEL / 'include', MODEL / 'driver/fuelgauge', MODEL / 'examples/host', charger,
        FRAMEWORK / 'include/platform',
        api / 'utils', api / 'core', api / 'host/shared', api / 'osal/shared', api / 'osal/uhdf',
        FRAMEWORK / 'core/common/include/host', FRAMEWORK / 'core/shared/include',
        FRAMEWORK / 'utils/include', utils / 'hcs_parser', ROOT / 'third_party/bounds_checking_function/include',
    ]
    flags = ['gcc', '-std=gnu11', '-D__USER__', '-Wall', '-Wextra', '-Werror', '-g', '-pthread',
             '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-fno-sanitize-recover=all']
    flags += ['-I' + str(path) for path in includes]
    hcgen = os.environ.get('HC_GEN') or FRAMEWORK / 'tools/hc-gen/build/hc-gen'
    hcb = work / 'product.hcb'
    board = ROOT / 'vendor/revoview/wukong100/hdf_config/khdf/hdf.hcs'
    fixtures = work / 'fixtures.hcb'
    if any(key in selected and key not in FIXTURE_MODULES for key in NATIVE):
        subprocess.run([hcgen, '-a', '-o', hcb, board], check=True)
    if any(key in selected for key in FIXTURE_MODULES):
        subprocess.run([hcgen, '-a', '-o', fixtures, HERE / 'fixtures.hcs'], check=True)
    sbuf = work / 'hdf_sbuf.o'
    subprocess.run(flags + ['-D__LITEOS__', '-c', utils / 'hdf_sbuf.c', '-o', sbuf], check=True)
    sources = [
        HERE / 'common.c', HERE / 'native_test.c', HERE / 'ump9620_mock.c', HERE / 'algorithm_test.c',
        HERE / 'ump9620_fgu_test.c', HERE / 'device_matrix_test.c',
        HERE / 'config_params_test.c', HERE / 'manager_params_test.c', HERE / 'mock_lifecycle_test.c',
        HERE / 'protocol_negative_test.c', HERE / 'sc8960x_api_test.c',
        ROOT / 'drivers/peripheral/battery/chipset/mock/battery_mock.c', charger / 'sc8960x_core.c',
        MODEL / 'driver/fuelgauge/ump9620_fgu_hdf.c', MODEL / 'driver/fuelgauge/ump9620_fgu_config.c',
        MODEL / 'config/battery_config_parser.c', utils / 'hdf_sbuf_impl_raw.c',
    ]
    sources += sorted((MODEL / 'src').glob('*.c'))
    sources += [utils / 'hcs_parser' / (name + '.c') for name in (
        'hcs_buildin_parser', 'hcs_parser', 'hcs_generate_tree', 'hcs_blob_if', 'hcs_tree_if', 'device_resource_if')]
    binary = work / 'native_test'
    subprocess.run(flags + sources + [sbuf, '-Wl,--wrap=OsalMemCalloc', '-o', binary], check=True)
    names = subprocess.check_output([binary, '--list'], text=True, timeout=10, env=TEST_ENV).splitlines()
    if len(names) != len(set(names)) or not all(any(n.startswith(m + '.') for n in names) for m in NATIVE):
        raise RuntimeError('Missing or duplicate native tests')
    return {name: [binary, fixtures if name.partition('.')[0] in FIXTURE_MODULES else hcb, name]
            for name in names if name.partition('.')[0] in selected}


def run_one(name, command, iteration):
    start = time.monotonic()
    print(f'RUN  {name} [{iteration}]', flush=True)
    try:
        result = subprocess.run(command, env=TEST_ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, errors='replace', timeout=30 if name.split('.')[0] in NATIVE else 300)
        code, output = result.returncode, result.stdout
    except subprocess.TimeoutExpired as exc:
        code, output = 124, (exc.output or b'').decode(errors='replace') + '\nTest timed out'
    if output:
        print(output.rstrip())
    status = 'PASS' if code == 0 else 'FAIL'
    seconds = round(time.monotonic() - start, 3)
    print(f'{status} {name} ({seconds}s)', flush=True)
    return dict(name=name, iteration=iteration, status=status, seconds=seconds, exit_code=code, output=output)


def write_reports(directory, results):
    directory.mkdir(parents=True, exist_ok=True)
    failures = sum(t['status'] == 'FAIL' for t in results)
    summary = dict(total=len(results), failed=failures, passed=len(results) - failures)
    (directory / 'results.json').write_text(json.dumps(dict(summary=summary, tests=results), indent=2),
                                            encoding='utf-8')
    suite = ET.Element('testsuite', name='HDF battery host', tests=str(len(results)), failures=str(failures))
    rows = []
    for t in results:
        case = ET.SubElement(suite, 'testcase', classname=t['name'].split('.')[0],
                             name=f"{t['name']} [{t['iteration']}]", time=str(t['seconds']))
        if t['exit_code']:
            ET.SubElement(case, 'failure', message=f"Exit {t['exit_code']}").text = t['output']
        else:
            ET.SubElement(case, 'system-out').text = t['output']
        log = html.escape(t['output'])
        details = f'<details><summary>Log</summary><pre>{log}</pre></details>' if log else ''
        rows.append(f"<tr><td>{html.escape(t['name'])}</td><td>{t['iteration']}</td>"
                    f"<td class=\"{t['status']}\">{t['status']}</td><td>{t['seconds']}</td><td>{details}</td></tr>")
    ET.ElementTree(suite).write(directory / 'junit.xml', encoding='utf-8', xml_declaration=True)
    page = ('<!doctype html><html lang="en"><meta charset="utf-8"><title>Battery host tests</title>'
            '<style>body{font:15px sans-serif;margin:32px;color:#24352f}table{border-collapse:collapse;width:100%}'
            'th,td{text-align:left;border-bottom:1px solid #ddd;padding:8px;vertical-align:top}'
            '.PASS{color:#006844}.FAIL{color:#ac261a}pre{white-space:pre-wrap;overflow-wrap:anywhere}</style>'
            f"<h1>HDF battery host tests</h1><p>{summary['passed']} passed, {failures} failed</p>"
            '<table><tr><th>Case or suite</th><th>Run</th><th>Status</th><th>Seconds</th><th>Output</th></tr>'
            + ''.join(rows) + '</table></html>')
    (directory / 'index.html').write_text(page, encoding='utf-8')
    print('Reports:', directory.resolve())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--module', choices=[*SCRIPTS, *NATIVE], action='append', help='Repeat for multiple suites')
    parser.add_argument('--case', help='Exact native case name, e.g. fgu.CounterWrapUp')
    parser.add_argument('--list', action='store_true', help='List selected suites and native cases')
    parser.add_argument('--repeat', type=int, default=1)
    parser.add_argument('--report-dir', type=Path, help='Write JSON, JUnit XML and HTML reports')
    args = parser.parse_args()
    if args.repeat < 1:
        parser.error('--repeat must be positive')
    selected = args.module or [*SCRIPTS, *NATIVE]
    if args.case:
        if args.case.split('.')[0] not in NATIVE:
            parser.error('--case requires a native case from --list')
        selected = [key for key in selected if key == args.case.split('.')[0]]
    commands = {name: [sys.executable, path] for name, path in SCRIPTS.items() if name in selected}
    with tempfile.TemporaryDirectory(prefix='battery-native-') as tmp:
        if any(key in selected for key in NATIVE):
            native = build_native(Path(tmp), selected)
            commands.update({name: command for name, command in native.items()
                             if not args.case or name == args.case})
        if not commands:
            parser.error('No matching tests')
        if args.list:
            print('\n'.join(commands))
            return 0
        results = [run_one(name, cmd, i) for i in range(1, args.repeat + 1) for name, cmd in commands.items()]
    if args.report_dir:
        write_reports(args.report_dir, results)
    failed = sum(t['exit_code'] != 0 for t in results)
    print(f"Battery host: {len(results) - failed} passed, {failed} failed (native cases and script suites)")
    return int(bool(failed))


if __name__ == '__main__':
    sys.exit(main())
