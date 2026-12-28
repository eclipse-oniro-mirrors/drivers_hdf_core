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

#include "sc8960x_typec.h"
#include "sc8960x_platform_config.h"

#include <linux/extcon.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/spinlock.h>
#include <linux/usb/phy.h>
#if IS_ENABLED(CONFIG_SPRD_BC1P2)
#include <linux/power/sprd-bc1p2.h>
#endif
#include "hdf_battery_manager.h"
#include "hdf_log.h"
#include "hdf_workqueue.h"
#include "osal_mem.h"

#define HDF_LOG_TAG hdf_sc8960x
#define SC_TYPEC_RETRY_MS 1000U
/* EXTCON_SINK in the Unisoc sc27xx Type-C provider. */
#define SC_TYPEC_EXTCON_SINK 3U

struct Sc8960xTypec {
    const char *path;
    void *owner;
    uint32_t pendingEvents;
    struct platform_device *provider;
    bool monitorsSink;
    HdfWorkQueue queue;
    HdfWork subscribeWork;
    HdfWork sampleWork;
};

/* BATTERY_CHARGER has one owner. Raw extcon callbacks can outlive unregistration, so the notifier blocks and
 * the lock must remain valid after the subscription is freed. */
static DEFINE_SPINLOCK(g_scTypecLock);
static struct Sc8960xTypec *g_scTypecListener;

static int ScTypecNotify(struct notifier_block *notifier, unsigned long attached, void *data);

static struct notifier_block g_scTypecUsbNotifier = {.notifier_call = ScTypecNotify};
static struct notifier_block g_scTypecHostNotifier = {.notifier_call = ScTypecNotify};
static struct notifier_block g_scTypecSinkNotifier = {.notifier_call = ScTypecNotify};

static int ScTypecNotify(struct notifier_block *notifier, unsigned long attached, void *data)
{
    struct Sc8960xTypec *typec;
    unsigned long flags;
    const char *event = "SINK";

    (void)data;
    spin_lock_irqsave(&g_scTypecLock, flags);
    typec = g_scTypecListener;
    if (typec == NULL) {
        spin_unlock_irqrestore(&g_scTypecLock, flags);
        return NOTIFY_DONE;
    }
    if (notifier == &g_scTypecHostNotifier) {
        typec->pendingEvents |= BATTERY_EVENT_INPUT_CHANGED;
    } else {
        typec->pendingEvents |= attached ? BATTERY_EVENT_INPUT_ATTACHED : BATTERY_EVENT_INPUT_DETACHED;
    }
    (void)HdfAddWork(&typec->queue, &typec->sampleWork);
    spin_unlock_irqrestore(&g_scTypecLock, flags);
    if (notifier != &g_scTypecSinkNotifier) {
        event = notifier == &g_scTypecUsbNotifier ? "USB" : "USB_HOST";
    }
    HDF_LOGE("SC8960x Type-C event=%{public}s action=%{public}s", event, attached ? "attach" : "detach");
    return NOTIFY_OK;
}

static void ScTypecResample(void *context)
{
    struct Sc8960xTypec *typec = context;
    unsigned long flags;
    uint32_t events;
    spin_lock_irqsave(&g_scTypecLock, flags);
    events = typec->pendingEvents;
    typec->pendingEvents = 0;
    spin_unlock_irqrestore(&g_scTypecLock, flags);
    if (events != 0) {
        (void)BatteryReportEvent(BATTERY_CHARGER, typec->owner, events);
    }
}

static int ScTypecRegister(struct Sc8960xTypec *typec, struct platform_device *provider)
{
    struct extcon_dev *extcon;
    int ret;

    /* The provider registers the extcon through devres during probe. */
    device_lock(&provider->dev);
    extcon = extcon_find_edev_by_node(provider->dev.of_node);
    if (IS_ERR(extcon)) {
        ret = PTR_ERR(extcon);
    } else if (extcon_get_state(extcon, SC_TYPEC_EXTCON_SINK) >= 0) {
        ret = extcon_register_notifier(extcon, SC_TYPEC_EXTCON_SINK, &g_scTypecSinkNotifier);
        typec->monitorsSink = ret == 0;
    } else {
        ret = extcon_register_notifier(extcon, EXTCON_USB, &g_scTypecUsbNotifier);
        if (ret == 0) {
            ret = extcon_register_notifier(extcon, EXTCON_USB_HOST, &g_scTypecHostNotifier);
            if (ret != 0) {
                (void)extcon_unregister_notifier(extcon, EXTCON_USB, &g_scTypecUsbNotifier);
            }
        }
    }
    device_unlock(&provider->dev);
    return ret;
}

static void ScTypecSubscribe(void *context)
{
    struct Sc8960xTypec *typec = context;
    struct device_node *node = of_find_node_by_path(typec->path);
    struct platform_device *provider;
    int ret;

    if (!of_device_is_available(node)) {
        HDF_LOGE("SC8960x Type-C node unavailable path=%{public}s, polling", typec->path);
        of_node_put(node);
        return;
    }
    provider = of_find_device_by_node(node);
    of_node_put(node);
    ret = provider == NULL ? -EPROBE_DEFER : ScTypecRegister(typec, provider);
    if (ret != 0) {
        if (provider != NULL) {
            put_device(&provider->dev);
        }
        if (ret == -EPROBE_DEFER) {
            (void)HdfAddDelayedWork(&typec->queue, &typec->subscribeWork, SC_TYPEC_RETRY_MS);
        } else {
            HDF_LOGE("SC8960x Type-C extcon subscribe failed ret=%{public}d, polling", ret);
        }
        return;
    }

    typec->provider = provider;
    HDF_LOGE("SC8960x Type-C extcon subscribed path=%{public}s source=%{public}s", typec->path,
        typec->monitorsSink ? "EXTCON_SINK" : "USB/USB_HOST");
    spin_lock_irq(&g_scTypecLock);
    g_scTypecListener = typec;
    spin_unlock_irq(&g_scTypecLock);
    (void)BatteryReportEvent(BATTERY_CHARGER, typec->owner, BATTERY_EVENT_INPUT_CHANGED);
}

int32_t Sc8960xTypecStart(void *owner, struct Sc8960xTypec **out)
{
    const char *path = SC8960X_TYPEC_PATH;
    struct Sc8960xTypec *typec;
    int32_t ret;

    if (owner == NULL || out == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    *out = NULL;
    if (path[0] == '\0') {
        return HDF_SUCCESS;
    }
    typec = OsalMemCalloc(sizeof(*typec));
    if (typec == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    typec->path = path;
    typec->owner = owner;
    ret = HdfWorkQueueInit(&typec->queue, "sc8960x_typec");
    if (ret != HDF_SUCCESS) {
        goto free_typec;
    }
    ret = HdfDelayedWorkInit(&typec->subscribeWork, ScTypecSubscribe, typec);
    if (ret != HDF_SUCCESS) {
        goto destroy_queue;
    }
    ret = HdfWorkInit(&typec->sampleWork, ScTypecResample, typec);
    if (ret != HDF_SUCCESS) {
        goto destroy_subscribe;
    }
    HDF_LOGE("SC8960x Type-C waiting for extcon path=%{public}s", path);
    if (!HdfAddDelayedWork(&typec->queue, &typec->subscribeWork, 0)) {
        ret = HDF_FAILURE;
        goto destroy_sample;
    }
    *out = typec;
    return HDF_SUCCESS;

destroy_sample:
    HdfWorkDestroy(&typec->sampleWork);
destroy_subscribe:
    HdfDelayedWorkDestroy(&typec->subscribeWork);
destroy_queue:
    HdfWorkQueueDestroy(&typec->queue);
free_typec:
    OsalMemFree(typec);
    return ret;
}

int32_t Sc8960xTypecGetSink(void)
{
    struct device *dev = NULL;
    struct extcon_dev *extcon;
    unsigned long flags;
    int32_t state;

    spin_lock_irqsave(&g_scTypecLock, flags);
    if (g_scTypecListener != NULL && g_scTypecListener->monitorsSink) {
        dev = get_device(&g_scTypecListener->provider->dev);
    }
    spin_unlock_irqrestore(&g_scTypecLock, flags);
    if (dev == NULL) {
        return -ENODEV;
    }

    /* The device reference keeps the provider alive. Its lock covers devres teardown. */
    device_lock(dev);
    extcon = extcon_find_edev_by_node(dev->of_node);
    state = IS_ERR(extcon) ? PTR_ERR(extcon) : extcon_get_state(extcon, SC_TYPEC_EXTCON_SINK);
    device_unlock(dev);
    put_device(dev);
    return state;
}

enum Sc8960xUsbSource Sc8960xUsbGetSource(unsigned int *maxCurrentMa)
{
    enum Sc8960xUsbSource source = SC8960X_USB_UNKNOWN;
    struct device_node *node;
    struct platform_device *provider;
    struct usb_phy *phy;
    enum usb_charger_type type;
    unsigned int minCurrentMa;

    *maxCurrentMa = 0;
    if (SC8960X_USB_PHY_PATH[0] == '\0') {
        return source;
    }
    node = of_find_node_by_path(SC8960X_USB_PHY_PATH);
    if (node == NULL) {
        return source;
    }
    provider = of_find_device_by_node(node);
    of_node_put(node);
    if (provider == NULL) {
        return source;
    }

    /* Keep the selected Wukong100 USB3 PHY bound for this read. */
    device_lock(&provider->dev);
    phy = usb_get_phy(USB_PHY_TYPE_USB3);
    if (IS_ERR(phy)) {
        goto release_provider;
    }
    if (phy->dev != &provider->dev || READ_ONCE(phy->chg_state) != USB_CHARGER_PRESENT) {
        goto release_phy;
    }
#if IS_ENABLED(CONFIG_SPRD_BC1P2)
    if (!(READ_ONCE(phy->flags) & CHARGER_DETECT_DONE)) {
        goto release_phy;
    }
#endif
    type = READ_ONCE(phy->chg_type);
    usb_phy_get_charger_current(phy, &minCurrentMa, maxCurrentMa);
    if (READ_ONCE(phy->chg_type) != type || READ_ONCE(phy->chg_state) != USB_CHARGER_PRESENT) {
        goto release_phy;
    }
    switch (type) {
        case SDP_TYPE: source = SC8960X_USB_SDP; break;
        case CDP_TYPE: source = SC8960X_USB_CDP; break;
        case DCP_TYPE: source = SC8960X_USB_DCP; break;
        default: break;
    }

release_phy:
    usb_put_phy(phy);
release_provider:
    device_unlock(&provider->dev);
    put_device(&provider->dev);
    return source;
}

void Sc8960xTypecStop(struct Sc8960xTypec *typec)
{
    struct platform_device *provider;
    struct extcon_dev *extcon;

    if (typec == NULL) {
        return;
    }
    (void)HdfCancelDelayedWorkSync(&typec->subscribeWork);
    provider = typec->provider;
    if (provider != NULL) {
        spin_lock_irq(&g_scTypecLock);
        g_scTypecListener = NULL;
        spin_unlock_irq(&g_scTypecLock);
        device_lock(&provider->dev);
        extcon = extcon_find_edev_by_node(provider->dev.of_node);
        if (!IS_ERR(extcon)) {
            if (typec->monitorsSink) {
                (void)extcon_unregister_notifier(extcon, SC_TYPEC_EXTCON_SINK, &g_scTypecSinkNotifier);
            } else {
                (void)extcon_unregister_notifier(extcon, EXTCON_USB_HOST, &g_scTypecHostNotifier);
                (void)extcon_unregister_notifier(extcon, EXTCON_USB, &g_scTypecUsbNotifier);
            }
        }
        device_unlock(&provider->dev);
        put_device(&provider->dev);
    }
    (void)HdfCancelWorkSync(&typec->sampleWork);
    HdfWorkDestroy(&typec->sampleWork);
    HdfDelayedWorkDestroy(&typec->subscribeWork);
    HdfWorkQueueDestroy(&typec->queue);
    OsalMemFree(typec);
}
