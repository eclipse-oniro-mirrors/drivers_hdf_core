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

"""Run the HDF battery driver and Linux power_supply adapter examples on the host."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
MODEL = HERE.parent
FRAMEWORK = MODEL.parents[1]
HDF = FRAMEWORK.parent
ROOT = HDF.parents[1]
UTILS = FRAMEWORK / 'utils/src'
SCENARIOS = {'observe': HERE / 'config/hdf.hcs', 'control': HERE / 'host/control_sim.hcs'}
PSY = HERE / 'psy_adapter'
PSY_SCENARIOS = {'psy-' + name: PSY / (name + '.hcs') for name in ('source', 'mixed', 'export')}


def build(work):
    api = HDF / 'interfaces/inner_api'
    includes = [
        HERE / 'host', PSY / 'host', MODEL / 'include', api / 'utils', api / 'core', api / 'host/shared',
        api / 'osal/shared', api / 'osal/uhdf', FRAMEWORK / 'core/common/include/host',
        FRAMEWORK / 'core/shared/include', FRAMEWORK / 'utils/include', UTILS / 'hcs_parser',
        ROOT / 'third_party/bounds_checking_function/include',
    ]
    flags = ['gcc', '-std=gnu11', '-D__USER__', '-Wall', '-Wextra', '-Werror', '-g',
             '-pthread', '-fsanitize=address,undefined', '-fno-omit-frame-pointer']
    flags += ['-I' + str(path) for path in includes]
    # Only the raw SBuf implementation is needed on the host.
    sbuf = work / 'hdf_sbuf.o'
    subprocess.run(flags + ['-D__LITEOS__', '-c', str(UTILS / 'hdf_sbuf.c'), '-o', str(sbuf)], check=True)
    sources = [
        HERE / 'host/example_test.c', HERE / 'charger_template/charger_template.c',
        HERE / 'fuelgauge_template/fuelgauge_template.c', MODEL / 'test/host/common.c',
        PSY / 'host/psy_example.c', MODEL / 'adapter/linux/battery_psy_source.c',
        MODEL / 'adapter/linux/battery_power_supply.c',
        MODEL / 'config/battery_config_parser.c', UTILS / 'hdf_sbuf_impl_raw.c',
    ]
    sources += sorted((MODEL / 'src').glob('*.c'))
    sources += [UTILS / 'hcs_parser' / (name + '.c') for name in (
        'hcs_buildin_parser', 'hcs_parser', 'hcs_generate_tree', 'hcs_blob_if', 'hcs_tree_if', 'device_resource_if')]
    binary = work / 'example_test'
    subprocess.run(flags + [str(source) for source in sources] + [str(sbuf), '-o', str(binary)], check=True)
    return binary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    scenarios = {**SCENARIOS, **PSY_SCENARIOS}
    parser.add_argument('--mode', choices=['all', 'both', 'psy', *scenarios], default='all')
    args = parser.parse_args()
    if args.mode == 'both':
        scenarios = SCENARIOS
    elif args.mode == 'psy':
        scenarios = PSY_SCENARIOS
    elif args.mode != 'all':
        scenarios = {args.mode: scenarios[args.mode]}
    local = FRAMEWORK / 'tools/hc-gen/build/hc-gen'
    hcgen = os.environ.get('HC_GEN') or (str(local) if local.is_file() else shutil.which('hc-gen'))
    if not hcgen:
        parser.error('Build hc-gen or set HC_GEN to its executable path.')
    with tempfile.TemporaryDirectory(prefix='hdf-battery-example-') as tmp:
        work = Path(tmp)
        binary = build(work)
        for name, source in scenarios.items():
            hcb = work / (name + '.hcb')
            subprocess.run([hcgen, '-a', '-o', str(hcb), str(source)], check=True)
            env = {**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0', 'UBSAN_OPTIONS': 'halt_on_error=1'}
            subprocess.run([str(binary), str(hcb), name], env=env, check=True, timeout=30)


if __name__ == '__main__':
    main()
