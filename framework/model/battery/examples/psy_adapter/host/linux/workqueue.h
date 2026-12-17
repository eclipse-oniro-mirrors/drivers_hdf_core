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
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
struct work_struct {
    void (*func)(struct work_struct *);
};
struct delayed_work { struct work_struct work; };
#define to_delayed_work(ptr) container_of(ptr, struct delayed_work, work)
#define INIT_WORK(item, callback) ((item)->func = (callback))
#define INIT_DELAYED_WORK(item, callback) INIT_WORK(&(item)->work, callback)
#define system_wq NULL
bool schedule_work(struct work_struct *work);
bool cancel_work_sync(struct work_struct *work);
bool schedule_delayed_work(struct delayed_work *item, unsigned long delay);
bool cancel_delayed_work_sync(struct delayed_work *item);
#define mod_delayed_work(queue, item, delay) schedule_delayed_work(item, delay)
