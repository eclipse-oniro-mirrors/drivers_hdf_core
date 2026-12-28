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

#ifndef HDF_SC8960X_TYPEC_H
#define HDF_SC8960X_TYPEC_H

#include "hdf_base.h"

struct Sc8960xTypec;

enum Sc8960xUsbSource {
    SC8960X_USB_UNKNOWN = 0,
    SC8960X_USB_SDP,
    SC8960X_USB_CDP,
    SC8960X_USB_DCP,
};

int32_t Sc8960xTypecStart(void *owner, struct Sc8960xTypec **typec);
/* Sleepable. Returns 1 for sink attached, 0 for detached, or a negative error. */
int32_t Sc8960xTypecGetSink(void);
/* Sleepable. The PHY publishes the input current budget in mA. */
enum Sc8960xUsbSource Sc8960xUsbGetSource(unsigned int *maxCurrentMa);
void Sc8960xTypecStop(struct Sc8960xTypec *typec);

#endif
