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
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import traceback
import xml.etree.ElementTree as ET

sys.dont_write_bytecode = True
from host_build import (FIXTURE_MODULES, NATIVE, SCENARIOS, SUITES, TEST_ENV, charger_commands,
                        example_commands, management_commands, native_commands, transport_commands)


def run_one(name, commands, iteration):
    start = time.monotonic()
    print(f'RUN  {name} [{iteration}]', flush=True)
    output = ''
    code = 0
    for command in commands:
        try:
            result = subprocess.run(command, env=TEST_ENV, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    text=True, errors='replace', timeout=30)
            code = result.returncode
            output += result.stdout
        except subprocess.TimeoutExpired as exc:
            code = 124
            output += (exc.output or b'').decode(errors='replace') + '\nTest timed out'
        if code:
            break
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


def prepare(name, build, results):
    start = time.monotonic()
    try:
        return build()
    except (AssertionError, OSError, ValueError, RuntimeError, subprocess.SubprocessError):
        output = traceback.format_exc()
        print(f'FAIL {name} build\n{output}', file=sys.stderr, flush=True)
        results.append(dict(name=name, iteration=1, status='FAIL', seconds=round(time.monotonic() - start, 3),
                            exit_code=1, output=output))
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--module', choices=['core', *SUITES, *NATIVE], action='append',
                        help='Repeat for multiple suites. core uses only the in-tree fixtures')
    parser.add_argument('--kernel-config', type=Path, help='Also check a generated Wukong100 .config in management')
    parser.add_argument('--case', help='Exact native case name, e.g. fgu.CounterWrapUp')
    parser.add_argument('--list', action='store_true', help='List selected suites and native cases')
    parser.add_argument('--repeat', type=int, default=1)
    parser.add_argument('--report-dir', type=Path, help='Write JSON, JUnit XML and HTML reports')
    parser.add_argument('--example-mode', choices=['all', 'both', 'psy', *SCENARIOS], default='all')
    args = parser.parse_args()
    if args.repeat < 1:
        parser.error('--repeat must be positive')
    selected = args.module or [*SUITES, *NATIVE]
    if 'core' in selected:
        selected.extend(FIXTURE_MODULES)
    if args.case:
        if args.case.split('.')[0] not in NATIVE:
            parser.error('--case requires a native case from --list')
        selected = [key for key in selected if key == args.case.split('.')[0]]
    if args.kernel_config and 'management' not in selected:
        parser.error('--kernel-config requires the management suite')
    if args.example_mode != 'all' and 'examples' not in selected:
        parser.error('--example-mode requires the examples suite')
    if not selected:
        parser.error('No matching tests')
    results = []
    with tempfile.TemporaryDirectory(prefix='hdf-battery-') as tmp:
        work = Path(tmp)
        suites = {
            'examples': lambda: example_commands(work, args.example_mode),
            'management': lambda: management_commands(work, args.kernel_config),
            'charger': lambda: charger_commands(work),
            'transport': lambda: transport_commands(work),
        }
        commands = {}
        for name, build in suites.items():
            if name not in selected:
                continue
            if args.list:
                print(name)
                continue
            steps = prepare(name, build, results)
            if steps:
                commands[name] = steps
        if any(key in selected for key in NATIVE):
            native = prepare('native', lambda: native_commands(work, selected), results)
            if native and args.case and args.case not in native:
                parser.error('No matching tests')
            if native:
                commands.update({name: steps for name, steps in native.items() if not args.case or name == args.case})
        if args.list:
            for name in commands:
                print(name)
            return int(bool(results))
        for i in range(1, args.repeat + 1):
            results.extend(run_one(name, steps, i) for name, steps in commands.items())
    if args.report_dir:
        write_reports(args.report_dir, results)
    failed = sum(t['exit_code'] != 0 for t in results)
    print(f"Battery host: {len(results) - failed} passed, {failed} failed (native cases and script suites)")
    return int(bool(failed))


if __name__ == '__main__':
    sys.exit(main())
