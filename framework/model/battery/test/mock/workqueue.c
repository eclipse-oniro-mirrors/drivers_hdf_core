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

/* Deterministic, single-threaded work queue for the host fixtures. Jobs run
 * only when a test drains immediate work or fires a particular timer. */
#include <assert.h>
#include <stdlib.h>
#include <linux/workqueue.h>
#include "host_workqueue.h"

int hostQueueCount;
static struct work_struct *ready[8];
static struct delayed_work *timers[8];

bool schedule_work(struct work_struct *work)
{
    for (size_t i = 0; i < ARRAY_SIZE(ready); ++i) {
        if (ready[i] == work) {
            return false;
        }
    }
    for (size_t i = 0; i < ARRAY_SIZE(ready); ++i) {
        if (!ready[i]) {
            ready[i] = work;
            return true;
        }
    }
    abort();
}

bool cancel_work_sync(struct work_struct *work)
{
    for (size_t i = 0; i < ARRAY_SIZE(ready); ++i) {
        if (ready[i] == work) {
            ready[i] = NULL;
            return true;
        }
    }
    return false;
}

bool delayed_work_pending(struct delayed_work *item)
{
    return item->pending;
}

bool cancel_delayed_work_sync(struct delayed_work *item)
{
    bool pending = item->pending;
    for (size_t i = 0; i < ARRAY_SIZE(timers); ++i) {
        if (timers[i] == item) {
            timers[i] = NULL;
        }
    }
    item->pending = false;
    return pending;
}

bool schedule_delayed_work(struct delayed_work *item, unsigned long delay)
{
    if (item->pending) {
        return false;
    }
    for (size_t i = 0; i < ARRAY_SIZE(timers); ++i) {
        if (!timers[i]) {
            timers[i] = item;
            item->pending = true;
            item->delay = delay;
            return true;
        }
    }
    abort();
}

bool mod_delayed_work(struct workqueue_struct *queue, struct delayed_work *item, unsigned long delay)
{
    (void)queue;
    bool pending = cancel_delayed_work_sync(item);
    schedule_delayed_work(item, delay);
    return pending;
}

struct workqueue_struct *alloc_workqueue(const char *name, unsigned int flags, int count)
{
    (void)name;
    (void)flags;
    (void)count;
    struct workqueue_struct *queue = calloc(1, sizeof(*queue));
    if (queue) {
        ++hostQueueCount;
    }
    return queue;
}

bool queue_delayed_work(struct workqueue_struct *queue, struct delayed_work *item, unsigned long delay)
{
    (void)queue;
    return schedule_delayed_work(item, delay);
}

void flush_workqueue(struct workqueue_struct *queue)
{
    (void)queue;
}

void destroy_workqueue(struct workqueue_struct *queue)
{
    --hostQueueCount;
    free(queue);
}

unsigned int HostDrainWork(void)
{
    unsigned int count = 0;
    for (size_t i = 0; i < ARRAY_SIZE(ready); ++i) {
        struct work_struct *work = ready[i];
        if (work) {
            ready[i] = NULL;
            work->func(work);
            ++count;
        }
    }
    for (size_t i = 0; i < ARRAY_SIZE(timers); ++i) {
        if (timers[i] && !timers[i]->delay) {
            HostFireTimer(timers[i]);
            ++count;
        }
    }
    return count;
}

struct delayed_work *HostFindTimer(unsigned long delay)
{
    for (size_t i = 0; i < ARRAY_SIZE(timers); ++i) {
        if (timers[i] && timers[i]->delay == delay) {
            return timers[i];
        }
    }
    return NULL;
}

void HostFireTimer(struct delayed_work *timer)
{
    assert(timer && cancel_delayed_work_sync(timer));
    timer->work.func(&timer->work);
}

void HostCheckWorkIdle(void)
{
    for (size_t i = 0; i < ARRAY_SIZE(ready); ++i) {
        assert(!ready[i]);
    }
    for (size_t i = 0; i < ARRAY_SIZE(timers); ++i) {
        assert(!timers[i]);
    }
    assert(!hostQueueCount);
}
