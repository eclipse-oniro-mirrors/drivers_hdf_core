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

#ifndef HDF_BATTERY_SERVICE_H
#define HDF_BATTERY_SERVICE_H

#include "hdf_battery_manager.h"

int32_t BatteryAttachService(struct HdfDeviceObject *device);
void BatteryDetachService(struct HdfDeviceObject *device);
bool BatteryPublishChanged(void);

/* Called without SERVICE. Concurrent notifications are possible. Only queue
 * work here and never synchronously unregister from inside the callback. */
typedef void (*BatteryObserver)(void *context);
int32_t BatterySetObserver(BatteryObserver observer, void *context);
/* Waits for in-flight callbacks. Drain queued work before freeing context. */
void BatteryClearObserver(void *context);

#endif
