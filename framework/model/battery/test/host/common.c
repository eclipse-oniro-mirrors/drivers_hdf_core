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

#include <stdlib.h>
#include <string.h>
#include "securec.h"
#include "osal_mem.h"
void *OsalMemAlloc(size_t size) { return malloc(size); }
void *OsalMemCalloc(size_t size) { return calloc(1, size); }
void OsalMemFree(void *memory) { free(memory); }
errno_t memcpy_s(void *dest, size_t capacity, const void *source, size_t count)
{
    if (dest == NULL || source == NULL || count > capacity) { return EINVAL; }
    memcpy(dest, source, count);
    return EOK;
}
