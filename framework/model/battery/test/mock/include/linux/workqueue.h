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

#pragma once
#include <stdbool.h>
#include <stddef.h>

#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

struct work_struct { void (*func)(struct work_struct *); };
struct delayed_work {
    struct work_struct work;
    bool pending;
    unsigned long delay;
};
struct workqueue_struct { int unused; };
#define to_delayed_work(ptr) container_of(ptr, struct delayed_work, work)
#define INIT_WORK(item, callback) ((item)->func = (callback))
#define INIT_DELAYED_WORK(item, callback) do { \
    INIT_WORK(&(item)->work, callback); \
    (item)->pending = false; \
    (item)->delay = 0; \
} while (0)
#define DECLARE_DELAYED_WORK(name, callback) struct delayed_work name = {{callback}, false, 0}
#define WQ_MEM_RECLAIM 1
#define WQ_UNBOUND 2
#define system_wq NULL

bool schedule_work(struct work_struct *work);
bool cancel_work_sync(struct work_struct *work);
bool schedule_delayed_work(struct delayed_work *item, unsigned long delay);
bool cancel_delayed_work_sync(struct delayed_work *item);
bool mod_delayed_work(struct workqueue_struct *queue, struct delayed_work *item, unsigned long delay);
bool queue_delayed_work(struct workqueue_struct *queue, struct delayed_work *item, unsigned long delay);
bool delayed_work_pending(struct delayed_work *item);
struct workqueue_struct *alloc_workqueue(const char *name, unsigned int flags, int count);
void flush_workqueue(struct workqueue_struct *queue);
void destroy_workqueue(struct workqueue_struct *queue);
extern int hostQueueCount;
