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
#include <stdatomic.h>
typedef struct { atomic_int value; } atomic_t;
#define ATOMIC_INIT(initial) { (initial) }
static inline void atomic_set(atomic_t *a, int value) { atomic_store(&a->value, value); }
static inline int atomic_read(const atomic_t *a) { return atomic_load(&a->value); }
static inline void atomic_inc(atomic_t *a) { atomic_fetch_add(&a->value, 1); }
static inline int atomic_dec_and_test(atomic_t *a) { return atomic_fetch_sub(&a->value, 1) == 1; }
