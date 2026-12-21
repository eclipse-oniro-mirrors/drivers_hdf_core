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

/* Linux mechanisms for the battery module; policy lives in src/. */
#include <linux/atomic.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>
#include <linux/suspend.h>
#include <linux/timekeeping.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include "battery_platform.h"
#include "hdf_battery_manager.h"

static DEFINE_MUTEX(g_sampleLock);
static DEFINE_MUTEX(g_snapshotLock);
static DEFINE_MUTEX(g_serviceLock);
static DEFINE_MUTEX(g_gaugeLock);
static DEFINE_MUTEX(g_chargerLock);
static atomic_t g_observerCalls = ATOMIC_INIT(0);
static DECLARE_WAIT_QUEUE_HEAD(g_observerIdle);

static struct mutex *BatteryLinuxLock(enum BatteryPlatformLock lock)
{
    switch (lock) {
        case BATTERY_LOCK_SAMPLE: return &g_sampleLock;
        case BATTERY_LOCK_SNAPSHOT: return &g_snapshotLock;
        case BATTERY_LOCK_SERVICE: return &g_serviceLock;
        case BATTERY_LOCK_GAUGE: return &g_gaugeLock;
        case BATTERY_LOCK_CHARGER: return &g_chargerLock;
        default: return NULL;
    }
}

void BatteryPlatformLock(enum BatteryPlatformLock lock)
{
    mutex_lock(BatteryLinuxLock(lock));
}

void BatteryPlatformUnlock(enum BatteryPlatformLock lock)
{
    mutex_unlock(BatteryLinuxLock(lock));
}

void BatteryPlatformObserverEnter(void)
{
    atomic_inc(&g_observerCalls);
}

void BatteryPlatformObserverLeave(void)
{
    if (atomic_dec_and_test(&g_observerCalls)) {
        wake_up_all(&g_observerIdle);
    }
}

void BatteryPlatformObserverDrain(void)
{
    wait_event(g_observerIdle, atomic_read(&g_observerCalls) == 0);
}

uint64_t BatteryPlatformNowMs(void)
{
    return ktime_get_boottime_ns() / NSEC_PER_MSEC;
}

static void BatterySampleWork(struct work_struct *work);
static DECLARE_DELAYED_WORK(g_sampleWork, BatterySampleWork);

static void BatterySampleWork(struct work_struct *work)
{
    uint32_t delayMs = BatteryManagerSampleAndPlan();
    (void)work;
    if (delayMs != 0) {
        /* Do not postpone an immediate event already queued during this cycle. */
        schedule_delayed_work(&g_sampleWork, msecs_to_jiffies(delayMs));
    }
}

void BatteryPlatformQueueSample(uint32_t delayMs)
{
    mod_delayed_work(system_wq, &g_sampleWork, msecs_to_jiffies(delayMs));
}

static int BatteryPmNotify(struct notifier_block *notifier, unsigned long event, void *data)
{
    (void)notifier;
    (void)data;
    switch (event) {
        case PM_SUSPEND_PREPARE:
            BatteryManagerSuspend();
            return NOTIFY_OK;
        case PM_POST_SUSPEND:
            BatteryManagerResume();
            return NOTIFY_OK;
        default:
            return NOTIFY_DONE;
    }
}

static struct notifier_block g_batteryPmNotifier = {
    .notifier_call = BatteryPmNotify,
};

int32_t BatteryPlatformRegisterPm(void)
{
    return register_pm_notifier(&g_batteryPmNotifier) == 0 ? HDF_SUCCESS : HDF_FAILURE;
}

void BatteryPlatformUnregisterPm(void)
{
    unregister_pm_notifier(&g_batteryPmNotifier);
    BatteryManagerResume();
}
