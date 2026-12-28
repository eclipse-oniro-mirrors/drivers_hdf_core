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

#ifndef HDF_SC8960X_WATCHDOG_H
#define HDF_SC8960X_WATCHDOG_H

#include "hdf_base.h"

struct Sc8960x;
struct Sc8960xWatchdog;

int32_t Sc8960xWatchdogCreate(struct Sc8960x *chip, struct Sc8960xWatchdog **out);
void Sc8960xWatchdogStart(struct Sc8960xWatchdog *watchdog);
void Sc8960xWatchdogStop(struct Sc8960xWatchdog *watchdog);
/* Waits for the last feed to finish before releasing the watchdog. */
void Sc8960xWatchdogDestroy(struct Sc8960xWatchdog *watchdog);

#endif
