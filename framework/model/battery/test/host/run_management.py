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

"""Compile the actual management/registry/HCS/service code; no hardware writes."""
from pathlib import Path
import os
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = next(p for p in HERE.parents if (p / 'drivers/hdf_core').is_dir())
MODEL = ROOT / 'drivers/hdf_core/framework/model/battery'
WORK = Path(tempfile.mkdtemp(prefix='hdf-battery-management-'))
shim = WORK / 'shim'
(shim / 'hilog').mkdir(parents=True)
(shim / 'hilog/log.h').write_text('extern unsigned hostInfoLogs;\n' +
    ''.join('#define HILOG_' + level + '(...) (++hostInfoLogs)\n' for level in ['INFO', 'ERROR']) +
    ''.join('#define HILOG_' + level + '(...) ((void)0)\n' for level in ['DEBUG', 'WARN']))
(shim / 'linux').mkdir()
(shim / 'linux/errno.h').write_text('#pragma once\n#include_next <linux/errno.h>\n')
(shim / 'linux/jiffies.h').write_text('#pragma once\n#define msecs_to_jiffies(ms) (ms)\n')
(shim / 'linux/limits.h').write_text('#pragma once\n#include <stdint.h>\n#define S32_MIN INT32_MIN\n')
(shim / 'linux/string.h').write_text('''#pragma once
#include <string.h>
#include <sys/types.h>
static inline ssize_t strscpy(char *to, const char *from, size_t size)
{ size_t n = strlen(from); if (n >= size) return -1; memcpy(to, from, n + 1); return (ssize_t)n; }
''')
(shim / 'linux/workqueue.h').write_text('''#pragma once
#include <stdbool.h>
#include <stddef.h>
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
struct work_struct { void (*func)(struct work_struct *); };
struct delayed_work { struct work_struct work; bool pending; };
#define to_delayed_work(work) container_of(work, struct delayed_work, work)
#define INIT_DELAYED_WORK(item, callback) do { (item)->work.func = callback; (item)->pending = false; } while (0)
#define system_wq ((void *)1)
static inline bool schedule_delayed_work(struct delayed_work *w, unsigned long delay)
{ (void)delay; w->pending = true; return true; }
static inline bool mod_delayed_work(void *q, struct delayed_work *w, unsigned long delay)
{ (void)q; return schedule_delayed_work(w, delay); }
static inline bool cancel_delayed_work_sync(struct delayed_work *w) { w->pending = false; return true; }
''')
(shim / 'linux/power_supply.h').write_text('''#pragma once
#include <stddef.h>
enum power_supply_property { POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_VOLTAGE_NOW,
    POWER_SUPPLY_PROP_CURRENT_NOW, POWER_SUPPLY_PROP_TEMP, POWER_SUPPLY_PROP_PRESENT,
    POWER_SUPPLY_PROP_HEALTH, POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_PROP_ONLINE };
enum { POWER_SUPPLY_STATUS_UNKNOWN, POWER_SUPPLY_STATUS_CHARGING, POWER_SUPPLY_STATUS_DISCHARGING,
    POWER_SUPPLY_STATUS_NOT_CHARGING, POWER_SUPPLY_STATUS_FULL };
enum { POWER_SUPPLY_HEALTH_UNKNOWN, POWER_SUPPLY_HEALTH_GOOD, POWER_SUPPLY_HEALTH_OVERHEAT,
    POWER_SUPPLY_HEALTH_OVERVOLTAGE, POWER_SUPPLY_HEALTH_COLD, POWER_SUPPLY_HEALTH_DEAD };
union power_supply_propval { int intval; };
struct power_supply_desc { const char *name; const enum power_supply_property *properties; size_t num_properties; };
struct power_supply { const struct power_supply_desc *desc; };
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); };
#define PSY_EVENT_PROP_CHANGED 1
#define NOTIFY_DONE 0
#define NOTIFY_OK 1
struct power_supply *power_supply_get_by_name(const char *name);
void power_supply_put(struct power_supply *psy);
int power_supply_get_property(struct power_supply *psy, enum power_supply_property property, union power_supply_propval *val);
int power_supply_reg_notifier(struct notifier_block *notifier);
void power_supply_unreg_notifier(struct notifier_block *notifier);
''')
board = ROOT / 'vendor/revoview/wukong100/hdf_config/khdf'
product_battery = board / 'battery/battery.hcs'
source = '#include "' + str(product_battery) + '"\n'
source += '''root {
    module = "management_test";
    battery_minimal_config {
        match_attr = "battery_minimal_config";
        configVersion = 1; deviceId = 1; mode = 0; estimator = 1; publishEstimate = 0;
        profileVerified = 0; diagnosticIntervalMs = 0;
        designCapacityMah = 5000; voltageUv = 4200000;
        chargeCurrentUa = 1500000; inputCurrentUa = 1500000;
        terminationCurrentUa = 120000; topOffMarginUv = 100000; topOffCurrentUa = 600000;
        minVoltageUv = 2500000; prechargeVoltageUv = 3000000; prechargeCurrentUa = 120000;
        rechargeDropUv = 200000; voltageHysteresisUv = 30000;
        coldDeciC = 0; hotDeciC = 450; temperatureHysteresisDeciC = 20;
        topOffHoldMs = 30000; prechargeTimeoutMs = 1800000; chargeTimeoutMs = 21600000;
        sampleMaxAgeMs = 10000; integrationMaxGapMs = 10000; restCurrentUa = 50000;
        restTimeMs = 300000; restCorrectionIntervalMs = 60000; restCorrectionPermille = 5;
        displayStepMs = 60000;
        ocvTable = [3000000, 0, 3600000, 200, 3800000, 500, 4000000, 800, 4200000, 1000];
    }
    wrong_gauge { match_attr = "wrong_gauge"; deviceId = 76; role = 0; }
    sample_only {
        match_attr = "sample_only";
        samplingPolicy { policy = "fixed"; defaultIntervalMs = 3500; }
    }
    bad_schedule {
        match_attr = "bad_schedule";
        samplingPolicy { policy = "missing"; }
    }
    custom_schedule {
        match_attr = "custom_schedule"; configVersion = 2; deviceId = 1;
        samplingPolicy {
            policy = "custom"; defaultIntervalMs = 1800;
            eventMergeMs = 30; eventDebounceMs = 80; maxEventDelayMs = 180;
            inputRecheckMs = 250; voltageDeltaUv = 5000; maxNotifyIntervalMs = 5000;
        }
    }
    gauge_only {
        match_attr = "gauge_only"; configVersion = 2; deviceId = 1;
        samplingPolicy { policy = "adaptive"; dischargingIntervalMs = 4500; }
    }
    unsafe_control {
        match_attr = "unsafe_control"; configVersion = 2; deviceId = 1;
        chargePolicy { mode = 1; }
    }
    no_id { match_attr = "no_id"; role = 0; }
    zero_id { match_attr = "zero_id"; deviceId = 0; role = 0; }
    wrong_role { match_attr = "wrong_role"; deviceId = 77; gaugeRef = &root.charger; }
    duplicate_id { match_attr = "duplicate_id"; deviceId = 3; role = 0; }
    battery_ump9620_psy_config {
        match_attr = "battery_ump9620_psy_config";
        configVersion = 1; deviceId = 10; role = 0; fieldMask = 0x17; pollIntervalMs = 0;
        supplyName = "sc27xx-fgu"; invertCurrent = 0; capacityScale = 1000;
    }
    battery_psy_gauge_config {
        match_attr = "battery_psy_gauge_config";
        configVersion = 1; deviceId = 11; role = 0; fieldMask = 0x3f; pollIntervalMs = 0;
        supplyName = "battery"; invertCurrent = 0;
    }
    gauge_test_config {
        configVersion = 1; fullCapacityMah = 5108;
        senseResistanceUohm = 4879; internalResistanceUohm = 164000;
        ocvTable = [3400000, 0, 3800000, 500, 4387000, 1000];
    }
    gauge_missing_profile {
        match_attr = "gauge_missing_profile"; configVersion = 1; fullCapacityMah = 5108;
    }
'''
cases = {
    'bad_capacity': 'designCapacityMah=0;',
    'bad_curve': 'ocvTable=[3000000,0,3000000,1000];',
    'bad_curve_count': 'ocvTable=[3000000,0,4200000];',
    'bad_timer': 'prechargeTimeoutMs=21600000;',
    'bad_temp': 'hotDeciC=0;',
    'bad_mode': 'mode=2;',
    'unverified': 'mode=1;',
    'control': 'mode=1; profileVerified=1; fullConfirmMs=3250;',
    'bad_confirm': 'fullConfirmMs=0;',
    'bad_confirm_high': 'fullConfirmMs=60001;',
    'schedule': 'samplingPolicy { defaultIntervalMs=6000; }',
    'bad_short': 'samplingPolicy { defaultIntervalMs=0; }',
    'bad_long': 'samplingPolicy { defaultIntervalMs=9000; }',
    'bad_retry': 'samplingPolicy { prepareRetryMs=3000; maxPrepareRetryMs=1000; }',
    'bad_event': 'samplingPolicy { eventDebounceMs=1000; maxEventDelayMs=200; }',
    'bad_hysteresis': 'samplingPolicy { policy="adaptive"; capacityHysteresisPercent=90; }',
    'bad_threshold': 'samplingPolicy { policy="adaptive"; criticalCapacityPercent=15; }',
    'negative_temp': 'coldDeciC=0xffffff9c;',
    'bad_type': 'chargeCurrentUa="1500000";',
    'bad_log_interval': 'diagnosticIntervalMs=1;',
    'bad_log_type': 'diagnosticIntervalMs="10000";',
}
for name, fields in cases.items():
    source += name + ' : battery_minimal_config { match_attr="' + name + '"; ' + fields + ' }\n'
for name, fields in {
    'gauge_no_temp': '',
    'gauge_zero_temp': 'constantTemperatureDeciC=0;',
    'gauge_negative_temp': 'constantTemperatureDeciC=0xffffff9c;',
    'gauge_bad_temp': 'constantTemperatureDeciC="200";',
    'gauge_bad_technology': 'technology=1;',
    'gauge_bad_version': 'configVersion=3;',
    'gauge_bad_sense': 'senseResistanceUohm=0x10000;',
    'gauge_bad_internal': 'internalResistanceUohm=1000001;',
    'gauge_bad_ocv_order': 'ocvTable=[3400000,0,3700000,500,3600000,1000];',
    'gauge_bad_ocv_end': 'ocvTable=[3400000,0,4387000,990];',
    'gauge_bad_boot_time': 'bootCalibMinOffSeconds="900";',
    'gauge_bad_boot_range': 'bootCalibLowDensityOcvUv=[3800000,3350000];',
    'gauge_bad_boot_range_count': 'bootCalibLowDensityOcvUv=[3350000,3800000,4150000];',
}.items():
    source += f'{name} : gauge_test_config {{ match_attr="{name}"; {fields} }}\n'
source += '''    gauge_sampling_disabled : fgu {
        match_attr = "gauge_sampling_disabled";
        enableSampling = 0; i2cBus = 7; i2cAddress = 0x55; chipId = 0x1234;
    }
'''
for name, fields in {
    'psy_standard': 'capacityScale=100;',
    'psy_bad_scale': 'capacityScale=10;',
    'psy_bad_type': 'capacityScale="1000";',
    'psy_recursive': 'supplyName="hdf_battery";',
}.items():
    source += name + ' : battery_ump9620_psy_config { match_attr="' + name + '"; ' + fields + ' }\n'
source += '}\n'
(WORK / 'test.hcs').write_text(source)
hcgen = ROOT / 'drivers/hdf_core/framework/tools/hc-gen/build/hc-gen'
subprocess.run([str(hcgen), '-a', '-o', str(WORK / 'test.hcb'), str(WORK / 'test.hcs')], check=True)
(WORK / 'other_product.hcs').write_text('''root {
    module = "other_battery_test";
    autonomousCell {
        match_attr = "autonomous_cell"; deviceId = 51; configVersion = 2; chargerRef = &root.charger;
        chargePolicy {
            policy = "hardware"; mode = 1; profileVerified = 1;
            sampleMaxAgeMs = 10000; maxInputVoltageUv = 5500000;
        }
    }
    customCell {
        match_attr = "custom_cell"; deviceId = 52; configVersion = 2; chargerRef = &root.charger;
        chargePolicy {
            policy = "test_policy"; mode = 1; profileVerified = 1; sampleMaxAgeMs = 10000;
        }
    }
    cell {
        match_attr = "other_battery_no_policy";
        configVersion = 2; deviceId = 53; batteryName = "Second cell";
        fullCapacityMah = 1800; internalResistanceUohm = 90000; technology = "Li-ion";
        ocvTable = [3100000, 0, 3700000, 440, 4200000, 1000];
        chargerRef = &root.charger;
    }
    legacyCell : cell {
        match_attr = "wukong100_battery"; deviceId = 56;
    }
    gaugeOnly {
        match_attr = "gauge_estimator"; deviceId = 57; configVersion = 2;
        fullCapacityMah = 1800;
        ocvTable = [3100000, 0, 3700000, 440, 4200000, 1000];
        estimatorPolicy {
            estimator = 1; publishEstimate = 1; displayStepMs = 60000;
            coldDeciC = 50; hotDeciC = 400;
            integrationMaxGapMs = 10000; restCurrentUa = 30000;
            restTimeMs = 300000; restCorrectionIntervalMs = 60000; restCorrectionPermille = 5;
        }
    }
    badEstimator : cell {
        match_attr = "bad_estimator";
        estimatorPolicy { estimator = 2; }
    }
    legacyCharger : charger {
        match_attr = "legacy_charger";
        chargePolicyRef = &root.legacyBattery.chargePolicy;
    }
    legacyBattery : cell {
        match_attr = "legacy_battery";
        chargerRef = &root.legacyCharger;
        chargePolicy {
            policy = "hardware"; mode = 0; profileVerified = 0;
            estimator = 0; publishEstimate = 1; sampleMaxAgeMs = 7000; maxInputVoltageUv = 5500000;
        }
    }
    conflictingBattery : cell {
        match_attr = "conflicting_battery"; chargerRef = &root.legacyCharger;
        chargePolicy { policy = "hardware"; mode = 1; profileVerified = 1;
            sampleMaxAgeMs = 7000; maxInputVoltageUv = 5500000; }
    }
    battery : cell {
        match_attr = "other_battery";
        chargePolicy {
            mode = 1; estimator = 0; publishEstimate = 0; profileVerified = 1;
            minVoltageUv = 2700000; prechargeVoltageUv = 3100000; prechargeCurrentUa = 100000;
            terminationCurrentUa = 80000; rechargeDropUv = 150000; topOffMarginUv = 50000;
            voltageHysteresisUv = 30000; coldDeciC = 50; hotDeciC = 400; temperatureHysteresisDeciC = 20;
            topOffHoldMs = 15000; prechargeTimeoutMs = 600000; chargeTimeoutMs = 3600000;
            sampleMaxAgeMs = 10000; integrationMaxGapMs = 10000; restCurrentUa = 30000;
            restTimeMs = 300000; restCorrectionIntervalMs = 60000; restCorrectionPermille = 5;
            displayStepMs = 60000;
        }
    }
    fgu {
        match_attr = "other_gauge"; configVersion = 2; chipName = "MockGauge";
        deviceId = 54; role = 0;
        enableSampling = 1; batteryRef = &root.battery;
    }
    charger {
        match_attr = "other_charger"; configVersion = 2; chipName = "MockCharger";
        deviceId = 55; role = 1;
        enableSampling = 1;
        chargeVoltageUv = 4200000; chargeCurrentUa = 900000; inputCurrentUa = 1200000;
    }
}
''')
subprocess.run([str(hcgen), '-a', '-o', str(WORK / 'other_product.hcb'), str(WORK / 'other_product.hcs')], check=True)
# Compile the actual product root, not just isolated example fragments.
# Match the product Makefile's -a HCB alignment (required by the native parser).
subprocess.run([str(hcgen), '-a', '-o', str(WORK / 'product.hcb'), str(board / 'hdf.hcs')], check=True)
subprocess.run([str(hcgen), '-d', '-o', str(WORK / 'product.hcs'), str(WORK / 'product.hcb')], check=True)
product_tree = (WORK / 'product.d.hcs').read_text()
for module in ['HDF_BATTERY_MANAGER', 'HDF_BATTERY_MANAGEMENT', 'HDF_BATTERY_UMP9620_FGU', 'HDF_CHARGER_SC8960X']:
    assert product_tree.count('moduleName = "' + module + '"') == 1, module
assert 'hdf_sc8960x_charger_config' not in product_tree
# The gauge slot is owned by the HDF UMP9620 driver now, so no psy gauge node
# may remain: two owners for one slot would be rejected at runtime.
assert 'moduleName = "HDF_BATTERY_PSY_SOURCE"' not in product_tree
assert 'moduleName = "HDF_BATTERY_CW2015"' not in product_tree
assert 'moduleName = "HDF_BATTERY_SGM41528"' not in product_tree

# Reproduce HCS/driver mismatch: a requested driver must survive in final .config.
board_kernel = ROOT / 'device/board/revoview/wukong100/kernel'
config_check = board_kernel / 'check_battery_config.sh'
board_defconfig = board_kernel / 'wukong100_defconfig'
for name, effective, expected in [
    ('good', board_defconfig.read_text(), 0),
    ('stale', board_defconfig.read_text().replace('CONFIG_DRIVERS_HDF_BATTERY=y',
        '# CONFIG_DRIVERS_HDF_BATTERY is not set').replace('CONFIG_DRIVERS_HDF_BATTERY_PSY_SOURCE=y',
        '# CONFIG_DRIVERS_HDF_BATTERY_PSY_SOURCE is not set'), 1),
]:
    generated = WORK / (name + '.config')
    generated.write_text(effective)
    result = subprocess.run(['sh', str(config_check), str(board_defconfig), str(generated)],
        text=True, capture_output=True)
    assert result.returncode == expected, result.stderr
    if expected != 0:
        assert 'CONFIG_DRIVERS_HDF_BATTERY=y missing' in result.stderr
        assert 'CONFIG_DRIVERS_HDF_BATTERY_PSY_SOURCE=y missing' in result.stderr
print('PASS build guard: rejects stale generated config before compiling an image')

# Verify that the product curve is a unit/order conversion of the actual patch.
import re
# Only ASCII DTS fields are inspected; the vendor patch has mixed encodings.
patch_text = (ROOT / 'kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch').read_text(encoding='latin1')
marker = 'diff --git a/arch/arm64/boot/dts/sprd/revodts/revo_cfg/revo_battery.dtsi '
profile_patch = patch_text.split(marker, 1)[1].split('\ndiff --git ', 1)[0]
curve_text = profile_patch.split('ocv-capacity-table-0 =', 1)[1].split(';', 1)[0]
expected_curve = [int(v) if i % 2 == 0 else int(v) * 10
    for pair in reversed(re.findall(r'<(\d+)\s+(\d+)>', curve_text)) for i, v in enumerate(pair)]
board_text = product_battery.read_text()
configured_curve = [int(v) for v in re.findall(r'\d+', board_text.split('ocvTable = [', 1)[1].split(']', 1)[0])]
assert configured_curve == expected_curve and len(configured_curve) == 42
print('PASS product: full HCS, unique owners, enabled build option, 21-point vendor curve conversion')
paths = ['drivers/hdf_core/framework/model/battery/include',
    'drivers/hdf_core/framework/model/battery/driver/fuelgauge',
    'drivers/hdf_core/framework/model/battery/src',
    'drivers/hdf_core/interfaces/inner_api/utils', 'drivers/hdf_core/interfaces/inner_api/core',
    'drivers/hdf_core/interfaces/inner_api/host/shared', 'drivers/hdf_core/interfaces/inner_api/osal/shared',
    'drivers/hdf_core/interfaces/inner_api/osal/uhdf', 'drivers/hdf_core/framework/core/common/include/host',
    'drivers/hdf_core/framework/core/shared/include', 'drivers/hdf_core/framework/utils/include',
    'drivers/hdf_core/framework/utils/src/hcs_parser', 'third_party/bounds_checking_function/include']
flags = ['-D__USER__', '-DCONFIG_DRIVERS_HDF_BATTERY_UMP9620_FGU=1', '-std=gnu11',
    '-Wall', '-Wextra', '-Werror', '-g', '-pthread', '-fsanitize=address,undefined',
    '-fno-omit-frame-pointer', '-I' + str(shim)] + ['-I' + str(ROOT / p) for p in paths]
# Check the callback signatures of drivers that are not linked into this host binary.
subprocess.run(['gcc'] + flags + ['-fsyntax-only', str(MODEL / 'driver/fuelgauge/ump9620_fgu_hdf.c'),
    str(ROOT / 'drivers/peripheral/battery/chipset/mock/battery_mock.c')], check=True)
objects = []
for name in ['hdf_sbuf', 'hdf_sbuf_impl_raw']:
    obj = WORK / (name + '.o')
    extra = ['-D__LITEOS__'] if name == 'hdf_sbuf' else []
    subprocess.run(['gcc'] + flags + extra + ['-c',
        str(ROOT / 'drivers/hdf_core/framework/utils/src' / (name + '.c')), '-o', str(obj)], check=True)
    objects.append(str(obj))
parser = [ROOT / 'drivers/hdf_core/framework/utils/src/hcs_parser' / (p + '.c') for p in
    ['hcs_buildin_parser', 'hcs_parser', 'hcs_generate_tree', 'hcs_blob_if', 'hcs_tree_if', 'device_resource_if']]
sources = [MODEL / 'src' / (p + '.c') for p in ['battery_scheduler', 'battery_event', 'battery_adaptive_policy', 'battery_profile', 'battery_estimator',
    'battery_charge_controller', 'battery_charge_policy', 'battery_standard_policy', 'battery_device_manager', 'hdf_battery_manager', 'battery_expansion']]
sources.append(MODEL / 'config/battery_config_parser.c')
sources.append(MODEL / 'driver/fuelgauge/ump9620_fgu_config.c')
binary = WORK / 'management_test'
subprocess.run(['gcc'] + flags + [str(HERE / 'management_test.c'), str(HERE / 'common.c')] +
    [str(p) for p in sources + parser] + objects + ['-o', str(binary)], check=True)
subprocess.run([str(binary), str(WORK / 'test.hcb'), str(WORK / 'product.hcb'), str(WORK / 'other_product.hcb')],
    env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'},
    check=True, timeout=30)
psy_binary = WORK / 'psy_source_test'
subprocess.run(['gcc'] + flags + [str(HERE / 'psy_source_test.c'), str(HERE / 'common.c')] +
    [str(p) for p in parser] + objects + ['-o', str(psy_binary)], check=True)
subprocess.run([str(psy_binary), str(WORK / 'test.hcb')],
    env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'}, check=True, timeout=30)

# Validate Kbuild selection without invoking a full product/kernel build.
makefile = ROOT / 'drivers/hdf_core/adapter/khdf/linux/model/battery/Makefile'
(WORK / 'paths.mk').write_text(f'''PRODUCT_PATH := vendor/revoview/wukong100
include {makefile.parents[2] / "Makefile"}
battery_dir := $(filter model/battery/,$(obj-y))
obj-y :=
include {makefile}
all:
\t@echo $(battery_dir) $(obj-y)
''')
options = {
    'PSY_SOURCE': 'battery_psy_source.o',
    'UMP9620_FGU': 'ump9620_fgu_hdf.o',
    'PSY': 'battery_power_supply.o',
    'SC8960X': 'sc8960x_hdf.o',
    'SC8960X_VBUS': 'sc8960x_vbus_regulator.o',
}
management = ['battery_scheduler', 'battery_event', 'battery_adaptive_policy', 'battery_profile', 'battery_estimator', 'battery_charge_controller', 'battery_charge_policy',
              'battery_standard_policy', 'battery_expansion', 'battery_management_config']
cases = [([], False), (list(options), False), ([], True), (list(options), True)]
for enabled, framework in cases + [([option], True) for option in options]:
    variables = ['CONFIG_DRIVERS_HDF_BATTERY_' + option + '=y' for option in enabled]
    variables += ['CONFIG_EXTCON=y', 'CONFIG_OF=y']
    if framework:
        variables.append('CONFIG_DRIVERS_HDF_BATTERY=y')
    selected = subprocess.check_output(['make', '-s', '-f', str(WORK / 'paths.mk'), 'all'] + variables,
        text=True, stderr=subprocess.PIPE).split()
    if not framework:
        assert not selected, selected
        continue
    assert selected.pop(0) == 'model/battery/'
    names = [Path(obj).name for obj in selected]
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
print('Test artifacts:', WORK)
