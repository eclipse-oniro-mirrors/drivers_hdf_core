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

"""Wukong100 host suite checks for the generated HCB, kernel options and Kbuild selection."""
from pathlib import Path
import re
import subprocess


def check_kernel_config(path):
    # The Wukong100 HCS uses native gauge and charger roles, not a PSY source.
    required = {'CONFIG_DRIVERS_HDF_BATTERY', 'CONFIG_DRIVERS_HDF_BATTERY_UMP9620_FGU',
                'CONFIG_DRIVERS_HDF_BATTERY_SC8960X', 'CONFIG_DRIVERS_HDF_BATTERY_SC8960X_VBUS'}
    options = dict(line.split('=', 1) for line in path.read_text().splitlines()
                   if line.startswith('CONFIG_') and '=' in line)
    missing = sorted(key for key in required if options.get(key) != 'y')
    if missing:
        raise ValueError(f"{path}: missing built-in battery drivers: {', '.join(missing)}")
    if options.get('CONFIG_CHARGER_SC8960X') in ('y', 'm'):
        raise ValueError(f'{path}: native SC8960x conflicts with the HDF charger and VBUS provider')
    print(f'PASS Wukong100 battery configuration: {path}')


def check_product(root, tree, product_battery):
    product_tree = tree.read_text()
    for module in ['HDF_BATTERY_MANAGER', 'HDF_BATTERY_MANAGEMENT', 'HDF_BATTERY_UMP9620_FGU', 'HDF_CHARGER_SC8960X']:
        assert product_tree.count('moduleName = "' + module + '"') == 1, module
    assert 'hdf_sc8960x_charger_config' not in product_tree
    # The gauge slot is owned by the HDF UMP9620 driver now, so no psy gauge node
    # may remain: two owners for one slot would be rejected at runtime.
    assert 'moduleName = "HDF_BATTERY_PSY_SOURCE"' not in product_tree
    assert 'moduleName = "HDF_BATTERY_CW2015"' not in product_tree
    assert 'moduleName = "HDF_BATTERY_SGM41528"' not in product_tree

    # Verify that the product curve is a unit/order conversion of the actual patch.
    # Only ASCII DTS fields are inspected; the vendor patch has mixed encodings.
    patch_text = (root / 'kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch').read_text(encoding='latin1')
    marker = 'diff --git a/arch/arm64/boot/dts/sprd/revodts/revo_cfg/revo_battery.dtsi '
    profile_patch = patch_text.partition(marker)[2].partition('\ndiff --git ')[0]
    curve_text = profile_patch.partition('ocv-capacity-table-0 =')[2].partition(';')[0]
    pairs = re.findall(r'<(\d+)\s+(\d+)>', curve_text)
    expected_curve = [value for uv, percent in reversed(pairs) for value in (int(uv), int(percent) * 10)]
    table = product_battery.read_text().partition('ocvTable = [')[2].partition(']')[0]
    configured_curve = [int(v) for v in re.findall(r'\d+', table)]
    if configured_curve != expected_curve or len(configured_curve) != 42:
        raise ValueError('Wukong100 HCS OCV curve differs from the 21-point kernel profile')
    print('PASS product: full HCS, unique owners, enabled build option, 21-point vendor curve conversion')


def check_kbuild(root):
    makefile = root / 'drivers/hdf_core/adapter/khdf/linux/model/battery/Makefile'

    options = {
        'PSY_SOURCE': 'battery_psy_source.o',
        'UMP9620_FGU': 'ump9620_fgu_hdf.o',
        'PSY': 'battery_power_supply.o',
        'SC8960X': 'sc8960x_hdf.o',
        'SC8960X_VBUS': 'sc8960x_vbus_regulator.o',
    }
    management = ['battery_scheduler', 'battery_event', 'battery_adaptive_policy', 'battery_profile',
                  'battery_estimator', 'battery_charge_controller', 'battery_charge_policy',
                  'battery_standard_policy', 'battery_expansion', 'battery_management_config']
    cases = [([], False), (list(options), False), ([], True), (list(options), True)]
    for enabled, framework in cases + [([option], True) for option in options]:
        variables = ['CONFIG_DRIVERS_HDF_BATTERY_' + option + '=y' for option in enabled]
        variables += ['CONFIG_EXTCON=y', 'CONFIG_OF=y']
        if framework:
            variables.append('CONFIG_DRIVERS_HDF_BATTERY=y')
        command = ['make', '-s', '-f', Path(__file__).with_name('kbuild.mk'), 'all',
                   'KHDF=' + str(makefile.parents[2]), *variables]
        selected = subprocess.check_output(command, text=True, stderr=subprocess.PIPE).split()
        if not framework:
            assert not selected, selected
            continue
        assert selected.pop(0) == 'model/battery/'
        names = [Path(obj).name for obj in selected]
        assert 'battery_mock.o' not in names
        assert names.count('battery_config_parser.o') == 1
        for option, obj in options.items():
            assert names.count(obj) == (option in enabled), (option, selected)
        assert names.count('ump9620_fgu_config.o') == ('UMP9620_FGU' in enabled)
        assert names.count('sc8960x_typec.o') == ('SC8960X' in enabled)
        assert names.count('sc8960x_config.o') == ('SC8960X' in enabled)
        for module in management:
            assert names.count(module + '.o') == 1, module
        for obj in selected:
            assert (makefile.parent / obj).with_suffix('.c').resolve().is_file(), obj
    print('PASS Kbuild: battery framework gates all five options, including SC8960x and VBUS')
