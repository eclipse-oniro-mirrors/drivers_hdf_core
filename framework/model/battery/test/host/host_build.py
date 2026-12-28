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

"""Build the native battery tests and examples in an isolated host directory."""
import os
from pathlib import Path
import shutil
import subprocess

from board_checks import check_kbuild, check_kernel_config, check_product

HERE = Path(__file__).resolve().parent
MODEL = HERE.parents[1]
FRAMEWORK = MODEL.parents[1]
HDF = FRAMEWORK.parent
ROOT = HDF.parents[1]
API = HDF / 'interfaces/inner_api'
UTILS = FRAMEWORK / 'utils/src'
CHARGER = MODEL / 'driver/charger/sc8960x-charger'
GAUGE = MODEL / 'driver/fuelgauge'
LINUX = MODEL / 'adapter/linux'
MOCK = MODEL / 'test/mock'
BOARD = ROOT / 'vendor/revoview/wukong100/hdf_config/khdf'
EXAMPLES = MODEL / 'examples'
SCENARIOS = {
    'observe': EXAMPLES / 'config/hdf.hcs',
    'control': EXAMPLES / 'host/control_sim.hcs',
    **{'psy-' + name: EXAMPLES / 'psy_adapter' / (name + '.hcs') for name in ('source', 'mixed', 'export')},
}
FIXTURE_MODULES = ('algorithm', 'config', 'manager', 'mock', 'protocol', 'scapi')
NATIVE = (*FIXTURE_MODULES, 'fgu', 'devices')
SUITES = ('examples', 'management', 'charger', 'transport')
TEST_ENV = {**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0', 'UBSAN_OPTIONS': 'halt_on_error=1'}
COMMON_INCLUDES = [
    MOCK / 'include', API / 'utils', API / 'core', API / 'host/shared', API / 'osal/shared', API / 'osal/uhdf',
    FRAMEWORK / 'core/common/include/host', FRAMEWORK / 'core/shared/include',
    FRAMEWORK / 'utils/include', UTILS / 'hcs_parser', FRAMEWORK / 'include/platform',
    ROOT / 'third_party/bounds_checking_function/include',
]
FLAGS = ['-D__USER__', '-Wall', '-Wextra', '-Werror', '-g', '-pthread', '-fsanitize=address,undefined',
         '-fno-omit-frame-pointer', '-fno-sanitize-recover=all']
PARSER = [UTILS / 'hcs_parser' / (name + '.c') for name in (
    'hcs_buildin_parser', 'hcs_parser', 'hcs_generate_tree', 'hcs_blob_if', 'hcs_tree_if', 'device_resource_if')]
FRAMEWORK_SOURCES = sorted((MODEL / 'src').glob('*.c')) + [MODEL / 'config/battery_config_parser.c']


def hc_gen(*args):
    local = FRAMEWORK / 'tools/hc-gen/build/hc-gen'
    tool = os.environ.get('HC_GEN') or (local if local.is_file() else shutil.which('hc-gen'))
    if not tool:
        raise FileNotFoundError('Build hc-gen or set HC_GEN to the executable path')
    subprocess.run([tool, *args], check=True)


def compile_hcs(work, source, name):
    out = work / (name + '.hcb')
    hc_gen('-a', '-o', out, source)
    return out


def build(work, name, sources, *, defines=(), includes=(), link=(), transport=False):
    # HDI may only see the wire protocol. Keep kernel management headers out
    # of its search path even when a full product tree is available.
    headers = MODEL / ('include/protocol' if transport else 'include')
    flags = FLAGS + list(defines) + ['-I' + str(path) for path in (headers, *COMMON_INCLUDES, *includes)]
    cc = ['gcc', '-std=gnu11', *flags]
    objects = []
    # Only hdf_sbuf.c needs the raw-only SBuf selection.
    for source in (UTILS / 'hdf_sbuf.c', UTILS / 'hdf_sbuf_impl_raw.c', HERE / 'common.c'):
        obj = work / (name + '-' + source.stem + '.o')
        # GCC warns about Clang's no_sanitize("cfi") in this shared HDF source.
        extra = ['-D__LITEOS__', '-Wno-error=attributes'] if source.name == 'hdf_sbuf.c' else []
        subprocess.run([*cc, *extra, '-c', source, '-o', obj], check=True)
        objects.append(obj)
    if transport:
        cc = ['g++', '-std=c++17', *flags]
    else:
        objects.extend(PARSER)
    binary = work / name
    subprocess.run([*cc, *sources, *objects, *link, '-o', binary], check=True)
    return binary


def native_commands(work, selected):
    fixtures = product = None
    if any(key in selected for key in FIXTURE_MODULES):
        fixtures = compile_hcs(work, HERE / 'fixtures.hcs', 'fixtures')
    if any(key in selected for key in ('fgu', 'devices')):
        product = compile_hcs(work, BOARD / 'hdf.hcs', 'native_product')
    sources = [
        HERE / 'native_test.c', HERE / 'ump9620_mock.c', HERE / 'algorithm_test.c',
        HERE / 'ump9620_fgu_test.c', HERE / 'device_matrix_test.c', HERE / 'config_params_test.c',
        HERE / 'manager_params_test.c', HERE / 'mock_lifecycle_test.c', HERE / 'protocol_negative_test.c',
        HERE / 'sc8960x_api_test.c', MOCK / 'battery_mock.c', MOCK / 'host_sync.c',
        CHARGER / 'sc8960x_core.c', GAUGE / 'ump9620_fgu_hdf.c', GAUGE / 'ump9620_fgu_config.c',
    ]
    binary = build(work, 'native_test', sources + FRAMEWORK_SOURCES, includes=[GAUGE, CHARGER],
                   link=['-Wl,--wrap=OsalMemCalloc'])
    names = subprocess.check_output([binary, '--list'], text=True, timeout=10, env=TEST_ENV).splitlines()
    if len(names) != len(set(names)) or {name.partition('.')[0] for name in names} != set(NATIVE):
        raise RuntimeError('Missing, unexpected or duplicate native tests')
    return {name: [[binary, fixtures if name.partition('.')[0] in FIXTURE_MODULES else product, name]]
            for name in names if name.partition('.')[0] in selected}


def example_commands(work, mode):
    sources = [
        EXAMPLES / 'host/example_test.c', EXAMPLES / 'charger_template/charger_template.c',
        EXAMPLES / 'fuelgauge_template/fuelgauge_template.c', EXAMPLES / 'psy_adapter/host/psy_example.c',
        LINUX / 'battery_psy_source.c', LINUX / 'battery_power_supply.c',
        MOCK / 'workqueue.c', MOCK / 'host_sync.c',
    ]
    binary = build(work, 'example_test', sources + FRAMEWORK_SOURCES, includes=[EXAMPLES / 'host'])
    return [[binary, compile_hcs(work, source, name), name] for name, source in SCENARIOS.items()
            if mode in ('all', name, 'psy' if name.startswith('psy-') else 'both')]


def management_commands(work, kernel_config):
    check_kernel_config(ROOT / 'device/board/revoview/wukong100/kernel/wukong100_defconfig')
    if kernel_config:
        check_kernel_config(kernel_config)
    check_kbuild(ROOT)
    product = compile_hcs(work, BOARD / 'hdf.hcs', 'product')
    hc_gen('-d', '-o', work / 'product.hcs', product)
    check_product(ROOT, work / 'product.d.hcs', BOARD / 'battery/battery.hcs')
    fixture = compile_hcs(work, HERE / 'management.hcs', 'management')
    other = compile_hcs(work, HERE / 'other_product.hcs', 'other_product')
    # These two sources are included by management_test.c for white-box checks.
    included = {'hdf_battery_service.c', 'battery_management_config.c'}
    sources = [s for s in FRAMEWORK_SOURCES if s.name not in included]
    sources += [HERE / 'management_test.c', GAUGE / 'ump9620_fgu_config.c', MOCK / 'host_sync.c']
    binary = build(work, 'management_test', sources, includes=[GAUGE, MODEL / 'src'],
                   defines=['-DBATTERY_TEST_COUNT_LOGS', '-DCONFIG_DRIVERS_HDF_BATTERY_UMP9620_FGU=1'])
    psy = build(work, 'psy_source_test', [HERE / 'psy_source_test.c', MOCK / 'workqueue.c'])
    return [[binary, fixture, product, other], [psy, fixture]]


def charger_commands(work):
    fixture = compile_hcs(work, HERE / 'sc8960x.hcs', 'charger')
    # sc8960x_test.c includes the registry, manager, service and Linux adapter.
    included = {'battery_device_manager.c', 'hdf_battery_manager.c', 'hdf_battery_service.c'}
    sources = [s for s in FRAMEWORK_SOURCES if s.name not in included]
    sources += [HERE / 'sc8960x_test.c', CHARGER / 'sc8960x_config.c', MOCK / 'workqueue.c']
    return [[build(work, name, sources, includes=[CHARGER, MODEL / 'src', LINUX], defines=defines), fixture]
            for name, defines in [('framework_test', []), ('extcon_test', ['-DSC8960X_TYPEC_EXTCON'])]]


def transport_commands(work):
    backend = ROOT / 'drivers/peripheral/battery/interfaces/hdi_service'
    types = ROOT / 'out/wukong100/gen/drivers/interface/battery'
    if not (types / 'v2_0/types.h').is_file():
        types = MOCK / 'hdi'
    sources = [HERE / 'transport_test.cpp'] + [backend / 'src' / (name + '.cpp') for name in
        ('hdf_battery_provider', 'hdf_battery_data_adapter', 'hdf_battery_backend')]
    return [[build(work, 'transport_test', sources, includes=[backend / 'include', types], transport=True)]]
