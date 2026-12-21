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

#include <assert.h>
#include <pthread.h>
#include "battery_platform.h"
#include "host_sync.h"

static pthread_mutex_t locks[] = {
    [BATTERY_LOCK_SAMPLE] = PTHREAD_MUTEX_INITIALIZER,
    [BATTERY_LOCK_SNAPSHOT] = PTHREAD_MUTEX_INITIALIZER,
    [BATTERY_LOCK_SERVICE] = PTHREAD_MUTEX_INITIALIZER,
    [BATTERY_LOCK_GAUGE] = PTHREAD_MUTEX_INITIALIZER,
    [BATTERY_LOCK_CHARGER] = PTHREAD_MUTEX_INITIALIZER,
};

static pthread_mutex_t observerMutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static unsigned int observers;
static unsigned int waiting;

void BatteryPlatformLock(enum BatteryPlatformLock lock)
{
    assert(pthread_mutex_lock(&locks[lock]) == 0);
}

void BatteryPlatformUnlock(enum BatteryPlatformLock lock)
{
    assert(pthread_mutex_unlock(&locks[lock]) == 0);
}

void BatteryPlatformObserverEnter(void)
{
    pthread_mutex_lock(&observerMutex);
    ++observers;
    pthread_mutex_unlock(&observerMutex);
}

void BatteryPlatformObserverLeave(void)
{
    pthread_mutex_lock(&observerMutex);
    assert(observers);
    if (--observers == 0) {
        pthread_cond_broadcast(&changed);
    }
    pthread_mutex_unlock(&observerMutex);
}

void BatteryPlatformObserverDrain(void)
{
    pthread_mutex_lock(&observerMutex);
    ++waiting;
    pthread_cond_broadcast(&changed);
    while (observers) {
        pthread_cond_wait(&changed, &observerMutex);
    }
    --waiting;
    pthread_mutex_unlock(&observerMutex);
}

void HostWaitForObserverDrains(unsigned int count)
{
    pthread_mutex_lock(&observerMutex);
    while (waiting < count) {
        pthread_cond_wait(&changed, &observerMutex);
    }
    pthread_mutex_unlock(&observerMutex);
}
