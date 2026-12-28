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
#include <pthread.h>

struct host_wait_queue {
    pthread_mutex_t lock;
    pthread_cond_t idle;
};

#define DECLARE_WAIT_QUEUE_HEAD(name) \
    struct host_wait_queue name = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER}
#define wait_event(queue, condition) do { \
    pthread_mutex_lock(&(queue).lock); \
    while (!(condition)) { \
        pthread_cond_wait(&(queue).idle, &(queue).lock); \
    } \
    pthread_mutex_unlock(&(queue).lock); \
} while (0)

static inline void wake_up_all(struct host_wait_queue *queue)
{
    pthread_mutex_lock(&queue->lock);
    pthread_cond_broadcast(&queue->idle);
    pthread_mutex_unlock(&queue->lock);
}
