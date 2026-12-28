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

#ifndef BATTERY_TEST_HOST_HILOG_H
#define BATTERY_TEST_HOST_HILOG_H

/* The management tests count diagnostics without linking the OHOS logger. */
#define HILOG_DEBUG(...) ((void)0)
#define HILOG_WARN(...) ((void)0)
#ifdef BATTERY_TEST_COUNT_LOGS
extern unsigned hostInfoLogs;
#define HILOG_INFO(...) (++hostInfoLogs)
#define HILOG_ERROR(...) (++hostInfoLogs)
#else
#define HILOG_INFO(...) ((void)0)
#define HILOG_ERROR(...) ((void)0)
#endif

#endif
