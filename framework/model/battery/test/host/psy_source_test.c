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

#include <assert.h>
#include "host_workqueue.h"
#include <stdio.h>
#include <stdlib.h>
#include "../../adapter/linux/battery_psy_source.c"
#include "hcs_blob_if.h"
#include "hcs_parser.h"

static int capacity = 1000, references, notifiers, changes;
static bool missing, ioError;
static void *registered;
static const enum power_supply_property properties[] = {POWER_SUPPLY_PROP_CAPACITY,
    POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_CURRENT_NOW, POWER_SUPPLY_PROP_TEMP,
    POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_HEALTH};
static const struct power_supply_desc description = {.name = "sc27xx-fgu", .properties = properties,
    .num_properties = ARRAY_SIZE(properties)};
static struct power_supply gauge = {.desc = &description};

struct power_supply *power_supply_get_by_name(const char *name)
{
    assert(strcmp(name, "sc27xx-fgu") == 0);
    if (missing) { return NULL; }
    ++references;
    return &gauge;
}
void power_supply_put(struct power_supply *psy) { assert(psy == &gauge && references > 0); --references; }
int power_supply_get_property(struct power_supply *psy, enum power_supply_property property,
    union power_supply_propval *val)
{
    assert(psy == &gauge);
    if (ioError) { return -EIO; }
    switch (property) {
        case POWER_SUPPLY_PROP_CAPACITY: val->intval = capacity; break;
        case POWER_SUPPLY_PROP_VOLTAGE_NOW: val->intval = 3800000; break;
        case POWER_SUPPLY_PROP_CURRENT_NOW: val->intval = -685000; break;
        case POWER_SUPPLY_PROP_TEMP: assert(false); return -EINVAL; /* Example must not trust synthetic TEMP. */
        case POWER_SUPPLY_PROP_PRESENT: val->intval = 1; break;
        default: return -EOPNOTSUPP;
    }
    return 0;
}
int power_supply_reg_notifier(struct notifier_block *notifier) { assert(notifier); ++notifiers; return 0; }
void power_supply_unreg_notifier(struct notifier_block *notifier) { assert(notifier); --notifiers; }
void BatteryChanged(void) { ++changes; }
int32_t BatteryReportEvent(enum BatteryRole role, void *context, uint32_t events)
{
    assert(role == BATTERY_GAUGE && context == registered && events == BATTERY_EVENT_CAPACITY_CHANGED);
    ++changes;
    return HDF_SUCCESS;
}
int32_t BatterySourceChanged(enum BatteryRole role, void *context)
{
    assert(role == BATTERY_GAUGE && context == registered);
    ++changes;
    return HDF_SUCCESS;
}
int32_t BatteryRegister(enum BatteryRole role, const struct DeviceResourceNode *property,
    const struct BatteryOps *ops, void *context)
{
    assert(role == BATTERY_GAUGE && property && ops && context);
    if (registered) { return HDF_ERR_DEVICE_BUSY; }
    registered = context;
    return HDF_SUCCESS;
}
void BatteryUnregister(enum BatteryRole role, void *context)
{ assert(role == BATTERY_GAUGE && registered == context); registered = NULL; }

static const struct DeviceResourceNode *Node(const struct DeviceResourceNode *root, const char *name)
{
    const struct DeviceResourceNode *node =
        DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE)->GetNodeByMatchAttr(root, name);
    assert(node);
    return node;
}

int main(int argc, char **argv)
{
    struct DeviceResourceNode *root = NULL;
    struct BatteryPsySourceConfig config;
    struct BatteryDeviceSample sample = {0};
    struct HdfDeviceObject device = {0}, duplicate = {0};
    struct BatteryPsySource *source;
    const char *bad[] = {"psy_bad_scale", "psy_bad_type", "psy_recursive"};
    size_t i;
    FILE *file;
    char *blob;
    long size;
    assert(argc == 2);
    file = fopen(argv[1], "rb"); assert(file && fseek(file, 0, SEEK_END) == 0);
    size = ftell(file); assert(size > 0); rewind(file);
    blob = malloc((size_t)size); assert(blob && fread(blob, 1, (size_t)size, file) == (size_t)size);
    fclose(file);
    assert(HcsCheckBlobFormat(blob, (uint32_t)size) && HcsDecompile(blob, HBC_HEADER_LENGTH, &root));
    assert(BatteryPsyParseConfig(Node(root, "battery_psy_gauge_config"), &config) == HDF_SUCCESS);
    assert(config.capacityScale == 100); /* Existing HCS without capacityScale stays compatible. */
    assert(BatteryPsyParseConfig(Node(root, "battery_ump9620_psy_config"), &config) == HDF_SUCCESS);
    assert(config.capacityScale == 1000 && config.fieldMask == 0x17 && !config.invertCurrent);
    /* The product gauge is the HDF UMP9620 driver now, so the example node is
     * the reference for this driver instead of a product psy gauge node. */
    for (i = 0; i < ARRAY_SIZE(bad); ++i) {
        assert(BatteryPsyParseConfig(Node(root, bad[i]), &config) == HDF_ERR_INVALID_PARAM);
    }
    device.property = Node(root, "battery_ump9620_psy_config");
    duplicate.property = device.property;
    assert(BatteryPsySourceInit(&device) == HDF_SUCCESS && notifiers == 1 && registered);
    source = device.priv;
    missing = true;
    assert(g_batteryPsyOps.prepare(source) == HDF_ERR_DEVICE_BUSY && references == 0);
    missing = false;
    assert(g_batteryPsyOps.prepare(source) == HDF_SUCCESS && references == 0);
    assert(BatteryPsyRead(source, &sample) == HDF_SUCCESS && sample.snapshot.capacityPercent == 100);
    assert(sample.snapshot.validMask == 0x17 && sample.snapshot.currentUa == -685000 &&
        sample.snapshot.voltageUv == 3800000);
    capacity = 523;
    assert(BatteryPsyRead(source, &sample) == HDF_SUCCESS && sample.snapshot.capacityPercent == 52);
    capacity = 1001;
    assert(BatteryPsyRead(source, &sample) == HDF_ERR_INVALID_PARAM && references == 0);
    source->config.capacityScale = 100; capacity = 100;
    assert(BatteryPsyRead(source, &sample) == HDF_SUCCESS && sample.snapshot.capacityPercent == 100);
    source->config.invertCurrent = 1;
    assert(BatteryPsyRead(source, &sample) == HDF_SUCCESS && sample.snapshot.currentUa == 685000);
    ioError = true;
    assert(BatteryPsyRead(source, &sample) == HDF_ERR_IO && references == 0);
    ioError = false; missing = true;
    assert(BatteryPsyRead(source, &sample) == HDF_ERR_INVALID_OBJECT);
    missing = false;
    assert(BatteryPsySourceInit(&duplicate) == HDF_ERR_DEVICE_BUSY && duplicate.priv == NULL && notifiers == 1);
    assert(BatteryPsyNotifier(&source->notifier, PSY_EVENT_PROP_CHANGED, &gauge) == NOTIFY_OK);
    assert(source->changedWork.pending);
    assert(HostDrainWork() == 1);
    assert(changes == 1);
    source->config.fieldMask = BATTERY_CAPACITY;
    BatteryPsyChangedWork(&source->changedWork.work);
    assert(changes == 2);
    BatteryPsySourceRelease(&device);
    HostCheckWorkIdle();
    assert(!registered && notifiers == 0 && references == 0);
    free(root); free(blob);
    puts("PASS UMP9620 psy: real config/read/lifecycle, permille normalization, excluded synthetic temperature,");
    puts("  current sign, absent supply, I/O failure, notifier and duplicate cleanup");
    return 0;
}
