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

#ifndef BATTERY_EXAMPLE_HOST_HILOG_H
#define BATTERY_EXAMPLE_HOST_HILOG_H

/* Host builds use printf in the scenario and do not link OHOS HiLog. */
#define HILOG_DEBUG(...) ((void)0)
#define HILOG_INFO(...) ((void)0)
#define HILOG_WARN(...) ((void)0)
#define HILOG_ERROR(...) ((void)0)

#endif
