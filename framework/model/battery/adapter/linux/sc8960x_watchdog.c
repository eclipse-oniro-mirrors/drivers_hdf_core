/*
 * Copyright (C) 2026 HiHope Open Source Organization .
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <linux/atomic.h>
#include <linux/jiffies.h>
#include <linux/workqueue.h>

#include "hdf_log.h"
#include "osal_mem.h"
#include "sc8960x_charger.h"
#include "sc8960x_watchdog.h"

#define HDF_LOG_TAG sc8960x_core
#define SC8960X_WDT_PERIOD_MS 15000
#define SC8960X_WDT_RETRY_MS 1000

struct Sc8960xWatchdog {
    struct Sc8960x *chip;
    struct workqueue_struct *queue;
    struct delayed_work work;
    atomic_t stopping;
};

static void Sc8960xWatchdogWork(struct work_struct *work)
{
    struct delayed_work *delayed = to_delayed_work(work);
    struct Sc8960xWatchdog *watchdog = container_of(delayed, struct Sc8960xWatchdog, work);
    uint32_t delay = SC8960X_WDT_PERIOD_MS;
    int32_t ret;

    if (atomic_read(&watchdog->stopping)) {
        return;
    }
    ret = Sc8960xFeedWatchdog(watchdog->chip);
    if (ret != HDF_SUCCESS) {
        HDF_LOGE("SC8960x feed watchdog failed: %{public}d", (int)ret);
        if (ret == HDF_ERR_NOT_SUPPORT) {
            return;
        }
        delay = SC8960X_WDT_RETRY_MS;
    }
    HDF_LOGI("SC8960x feed watchdog ok === >>>: %{public}d", (int)ret);
    if (!atomic_read(&watchdog->stopping)) {
        queue_delayed_work(watchdog->queue, delayed, msecs_to_jiffies(delay));
    }
}

int32_t Sc8960xWatchdogCreate(struct Sc8960x *chip, struct Sc8960xWatchdog **out)
{
    struct Sc8960xWatchdog *watchdog = OsalMemCalloc(sizeof(*watchdog));
    if (watchdog == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    watchdog->chip = chip;
    atomic_set(&watchdog->stopping, 0);
    INIT_DELAYED_WORK(&watchdog->work, Sc8960xWatchdogWork);
    watchdog->queue = alloc_workqueue("sc8960x_wdt", WQ_MEM_RECLAIM | WQ_UNBOUND, 1);
    if (watchdog->queue == NULL) {
        OsalMemFree(watchdog);
        return HDF_ERR_MALLOC_FAIL;
    }
    *out = watchdog;
    return HDF_SUCCESS;
}

void Sc8960xWatchdogStart(struct Sc8960xWatchdog *watchdog)
{
    atomic_set(&watchdog->stopping, 0);
    if (!delayed_work_pending(&watchdog->work)) {
        queue_delayed_work(watchdog->queue, &watchdog->work, 0);
    }
}

void Sc8960xWatchdogStop(struct Sc8960xWatchdog *watchdog)
{
    atomic_set(&watchdog->stopping, 1);
    cancel_delayed_work_sync(&watchdog->work);
}

void Sc8960xWatchdogDestroy(struct Sc8960xWatchdog *watchdog)
{
    if (watchdog == NULL) {
        return;
    }
    Sc8960xWatchdogStop(watchdog);
    flush_workqueue(watchdog->queue);
    destroy_workqueue(watchdog->queue);
    OsalMemFree(watchdog);
}
