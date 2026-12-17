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

"""Exercise SC8960x sampling/lifecycle with real HCS and simulated I2C/PMIC."""
from pathlib import Path
import os
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = next(p for p in HERE.parents if (p / 'drivers/hdf_core').is_dir())
MODEL = ROOT / 'drivers/hdf_core/framework/model/battery'
WORK = Path(tempfile.mkdtemp(prefix='hdf-sc8960x-sampling-'))
shim = WORK / 'shim'
(shim / 'linux').mkdir(parents=True)
(shim / 'hilog').mkdir()
(shim / 'hilog/log.h').write_text(''.join('#define HILOG_' + level + '(...) ((void)0)\n'
    for level in ['DEBUG', 'INFO', 'WARN', 'ERROR']))
(shim / 'linux/mutex.h').write_text('''#pragma once
#include <pthread.h>
struct mutex { pthread_mutex_t native; };
#define DEFINE_MUTEX(name) struct mutex name = {PTHREAD_MUTEX_INITIALIZER}
#define mutex_lock(lock) pthread_mutex_lock(&(lock)->native)
#define mutex_unlock(lock) pthread_mutex_unlock(&(lock)->native)
''')
(shim / 'linux/atomic.h').write_text('''#pragma once
#include <stdatomic.h>
typedef struct { atomic_int value; } atomic_t;
static inline void atomic_set(atomic_t *a, int value) { atomic_store(&a->value, value); }
static inline int atomic_read(const atomic_t *a) { return atomic_load(&a->value); }
''')
(shim / 'linux/jiffies.h').write_text('#pragma once\n#define msecs_to_jiffies(ms) (ms)\n')
(shim / 'linux/ktime.h').write_text('#pragma once\n')
(shim / 'linux/timekeeping.h').write_text('''#pragma once
#include <stdint.h>
#define NSEC_PER_MSEC 1000000ULL
uint64_t ktime_get_boottime_ns(void);
''')
(shim / 'linux/suspend.h').write_text('''#pragma once
#define PM_SUSPEND_PREPARE 3
#define PM_POST_SUSPEND 4
#define NOTIFY_DONE 0
#define NOTIFY_OK 1
struct notifier_block {
    int (*notifier_call)(struct notifier_block *, unsigned long, void *);
};
int register_pm_notifier(struct notifier_block *notifier);
int unregister_pm_notifier(struct notifier_block *notifier);
''')
(shim / 'linux/workqueue.h').write_text('''#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
struct work_struct { void (*func)(struct work_struct *); };
struct delayed_work { struct work_struct work; bool pending; unsigned long delay; };
struct workqueue_struct { int unused; };
extern int hostQueueCount;
#define to_delayed_work(work) container_of(work, struct delayed_work, work)
#define INIT_DELAYED_WORK(item, callback) do { (item)->work.func = (callback); (item)->pending = false; } while (0)
#define DECLARE_DELAYED_WORK(name, callback) struct delayed_work name = {{callback}, false, 0}
#define WQ_MEM_RECLAIM 1
#define WQ_UNBOUND 2
#define system_wq ((void *)1)
static inline struct workqueue_struct *alloc_workqueue(const char *name, unsigned flags, int count)
{ (void)name; (void)flags; (void)count; struct workqueue_struct *q = calloc(1, sizeof(*q)); if (q) ++hostQueueCount; return q; }
static inline bool delayed_work_pending(struct delayed_work *w) { return w->pending; }
static inline bool schedule_delayed_work(struct delayed_work *w, unsigned long delay)
{ if (w->pending) return false; w->delay = delay; w->pending = true; return true; }
static inline bool mod_delayed_work(void *q, struct delayed_work *w, unsigned long delay)
{ (void)q; w->delay = delay; w->pending = true; return true; }
static inline bool queue_delayed_work(struct workqueue_struct *q, struct delayed_work *w, unsigned long delay)
{ (void)q; return schedule_delayed_work(w, delay); }
static inline bool cancel_delayed_work_sync(struct delayed_work *w) { w->pending = false; return true; }
static inline void flush_workqueue(struct workqueue_struct *q) { (void)q; }
static inline void destroy_workqueue(struct workqueue_struct *q) { --hostQueueCount; free(q); }
''')

product = ROOT / 'vendor/revoview/wukong100/hdf_config/khdf/hdf.hcs'
hcgen = ROOT / 'drivers/hdf_core/framework/tools/hc-gen/build/hc-gen'
(WORK / 'test.hcs').write_text(f'#include "{product}"\n' + '''root {
    charger_sampling_disabled : charger {
        match_attr = "charger_sampling_disabled";
        enableSampling = 0;
        chargeVoltageUv = 4400000;
    }
    observePolicy { mode = 0; }
    charger_observe : charger {
        match_attr = "charger_observe";
        chargePolicy { mode = 0; }
    }
    charger_ac : charger {
        match_attr = "charger_ac";
        inputType = "ac"; inputVoltageUv = 5000000; inputCurrentUa = 900000;
    }
    bad_ac : charger {
        match_attr = "bad_ac"; inputType = "ac";
    }
    bad_voltage : charger_ac {
        match_attr = "bad_voltage"; inputVoltageUv = 9000000;
    }
    bad_source : charger {
        match_attr = "bad_source"; inputType = "unknown";
    }
    conflicting_policy : charger {
        match_attr = "conflicting_policy"; chargePolicyRef = &root.observePolicy;
    }
}
''')
subprocess.run([str(hcgen), '-a', '-o', str(WORK / 'test.hcb'), str(WORK / 'test.hcs')], check=True)
paths = ['drivers/hdf_core/framework/model/battery/include',
    'drivers/hdf_core/framework/model/battery/driver/charger/sc8960x-charger',
    'drivers/hdf_core/framework/model/battery/src', 'drivers/hdf_core/framework/model/battery/adapter/linux',
    'drivers/hdf_core/interfaces/inner_api/utils', 'drivers/hdf_core/interfaces/inner_api/core',
    'drivers/hdf_core/interfaces/inner_api/host/shared', 'drivers/hdf_core/interfaces/inner_api/osal/shared',
    'drivers/hdf_core/interfaces/inner_api/osal/uhdf', 'drivers/hdf_core/framework/core/common/include/host',
    'drivers/hdf_core/framework/core/shared/include', 'drivers/hdf_core/framework/utils/include',
    'drivers/hdf_core/framework/utils/src/hcs_parser', 'drivers/hdf_core/framework/include/platform',
    'third_party/bounds_checking_function/include']
flags = ['-D__USER__',
    '-Wall', '-Wextra', '-Werror', '-g', '-pthread', '-fsanitize=address,undefined',
    '-fno-omit-frame-pointer', '-I' + str(shim)] + ['-I' + str(ROOT / p) for p in paths]
parser = [ROOT / 'drivers/hdf_core/framework/utils/src/hcs_parser' / (p + '.c') for p in
    ['hcs_buildin_parser', 'hcs_parser', 'hcs_generate_tree', 'hcs_blob_if', 'hcs_tree_if', 'device_resource_if']]
parser.append(MODEL / 'config/battery_config_parser.c')
parser.append(MODEL / 'driver/charger/sc8960x-charger/sc8960x_config.c')
common = [ROOT / 'drivers/hdf_core/framework/utils/src' / (p + '.c') for p in ['hdf_sbuf', 'hdf_sbuf_impl_raw']]
objects = []
for item in common:
    obj = WORK / (item.stem + '.o')
    # Exercise raw kernel buffers; the OHOS userspace IPC namespace loader is
    # unavailable on the host and is not part of this driver/service test.
    raw_only = ['-D__LITEOS__'] if item.stem == 'hdf_sbuf' else []
    subprocess.run(['gcc', '-std=gnu11'] + flags + raw_only + ['-c', str(item), '-o', str(obj)], check=True)
    objects.append(str(obj))
management = [MODEL / 'src' / (name + '.c') for name in ['battery_scheduler', 'battery_event', 'battery_adaptive_policy', 'battery_profile', 'battery_estimator',
    'battery_charge_controller', 'battery_charge_policy', 'battery_standard_policy', 'battery_expansion',
    'battery_management_config']]
for extcon in [False, True]:
    binary = WORK / ('extcon_test' if extcon else 'framework_test')
    defines = ['-DSC8960X_TYPEC_EXTCON'] if extcon else []
    subprocess.run(['gcc', '-std=gnu11'] + flags + defines + [str(HERE / 'sc8960x_test.c'),
        str(HERE / 'common.c')] +
        [str(p) for p in parser + management] + objects + ['-o', str(binary)], check=True)
    subprocess.run([str(binary), str(WORK / 'test.hcb')], env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'},
        check=True, timeout=30)
print('Test artifacts:', WORK)
