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

#include "battery_manager_context.h"
#include "battery_platform.h"

#define BATTERY_ORDINARY_EVENTS (BATTERY_EVENT_CAPACITY_CHANGED | BATTERY_EVENT_TEMPERATURE | \
    BATTERY_EVENT_CHARGE_CHANGED)

const struct BatteryEventConfig g_batteryDefaultEvents = {
    .eventMergeMs = 50, .eventDebounceMs = 100, .inputRecheckMs = 300, .maxEventDelayMs = 500,
    .voltageDeltaUv = 10000, .currentDeltaUa = 50000, .temperatureDeltaDeciC = 10,
    .remainingDeltaUah = 10000, .maxNotifyIntervalMs = 30000,
};

bool BatteryEventConfigValid(const struct BatteryEventConfig *c)
{
    if (!c->maxEventDelayMs && !c->maxNotifyIntervalMs) {
        return true; /* C callers predating event configuration. */
    }
    return c->eventMergeMs <= c->maxEventDelayMs && c->eventDebounceMs <= c->maxEventDelayMs &&
        c->maxEventDelayMs <= 5000 && c->inputRecheckMs <= 5000 &&
        c->maxNotifyIntervalMs >= 1000 && c->maxNotifyIntervalMs <= 300000;
}

static const struct BatteryEventConfig *EventConfig(const struct BatteryManagerContext *manager)
{
    const struct BatteryEventConfig *config = &BatterySchedulerConfig(manager)->events;
    return config->maxEventDelayMs ? config : &g_batteryDefaultEvents;
}

static uint32_t Pending(const struct BatteryEventContext *events)
{
    return events->system | events->pending[BATTERY_CHARGER] | events->pending[BATTERY_GAUGE];
}

/* Called under SAMPLE. A regular event may move its own debounce deadline,
 * but cannot postpone a pending immediate wake, a retry or a protection check. */
void BatteryQueueEvent(struct BatteryManagerContext *manager, int role, uint32_t bits)
{
    struct BatterySchedulerContext *scheduler = &manager->scheduler;
    struct BatteryEventContext *events = &scheduler->events;
    const struct BatteryEventConfig *config = EventConfig(manager);
    uint64_t now = BatteryPlatformNowMs();
    uint32_t pending = Pending(events);
    uint64_t wake;
    if (role == BATTERY_ROLE_COUNT) {
        events->system |= bits;
    } else {
        events->pending[role] |= bits;
    }
    if (!pending) {
        events->firstMs = now;
    }
    if (bits & BATTERY_EVENT_INPUT_DETACHED) {
        events->recheckMs = 0;
    } else if ((bits & BATTERY_EVENT_INPUT_ATTACHED) && config->inputRecheckMs) {
        events->recheckMs = now + config->inputRecheckMs;
    }
    if ((bits | pending) & ~BATTERY_ORDINARY_EVENTS) {
        events->dueMs = now;
    } else {
        uint64_t latest = events->firstMs + config->maxEventDelayMs;
        uint64_t due = now + (pending ? config->eventDebounceMs : config->eventMergeMs);
        events->dueMs = due < latest ? due : latest;
    }
    if (manager->suspended) {
        return;
    }
    wake = events->dueMs;
    if (scheduler->nextWorkAtMs && scheduler->nextWorkAtMs < wake) {
        wake = scheduler->nextWorkAtMs;
    }
    BatteryPlatformQueueSample(wake > now ? (uint32_t)(wake - now) : 0);
}

/* Consume once at the start of a full cycle. Keep the role masks separate
 * until this point so removal cannot transfer a pending event to a new owner. */
uint32_t BatteryConsumeEvents(struct BatteryManagerContext *manager, uint64_t now)
{
    struct BatterySchedulerContext *scheduler = &manager->scheduler;
    struct BatteryEventContext *events = &scheduler->events;
    int role;
    if (events->recheckMs && now >= events->recheckMs) {
        events->pending[BATTERY_CHARGER] |= BATTERY_EVENT_INPUT_CHANGED;
        events->recheckMs = 0;
    }
    events->cycleEvents = Pending(events);
    events->cycleSources = 0;
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        if (events->pending[role] != 0) {
            events->cycleSources |= 1U << role;
            events->pending[role] = 0;
        }
    }
    events->system = 0;
    if (events->cycleEvents) {
        scheduler->normalAtMs = 0;
    }
    return events->cycleEvents;
}

static bool DeltaReached(int32_t value, int32_t previous, uint32_t threshold)
{
    int64_t delta = (int64_t)value - previous;
    return delta != 0 && (delta < 0 ? -delta : delta) >= threshold;
}

static bool Crossed(int32_t value, int32_t previous, int32_t threshold)
{
    return (value >= threshold) != (previous >= threshold);
}

bool BatteryNotificationDue(const struct BatteryManagerContext *manager, bool urgent, uint64_t now)
{
    const struct BatterySnapshotContext *cache = &manager->snapshot;
    const struct BatterySnapshot *a = &cache->published;
    const struct BatterySnapshot *b = &cache->notified;
    const struct BatteryEventConfig *config = EventConfig(manager);
    const struct BatteryProfile *profile = &manager->management.config.profile;
    if (urgent || cache->notificationPending || !cache->hasNotified) {
        return true;
    }
    if (a->sequence == b->sequence) {
        return false;
    }
    if (now < cache->notifiedAtMs || now - cache->notifiedAtMs >= config->maxNotifyIntervalMs ||
        a->validMask != b->validMask || memcmp(a->devices, b->devices, sizeof(a->devices)) != 0 ||
        a->capacityPercent != b->capacityPercent || a->present != b->present || a->health != b->health ||
        a->status != b->status || a->plugged != b->plugged || a->fullCapacityUah != b->fullCapacityUah ||
        a->pluggedMaxCurrentUa != b->pluggedMaxCurrentUa || a->pluggedMaxVoltageUv != b->pluggedMaxVoltageUv ||
        strcmp(a->technology, b->technology) != 0) {
        return true;
    }
    if ((a->validMask & BATTERY_TEMPERATURE) && profile->hotDeciC > profile->coldDeciC &&
        (Crossed(a->temperatureDeciC, b->temperatureDeciC, profile->hotDeciC) ||
        (a->temperatureDeciC <= profile->coldDeciC) != (b->temperatureDeciC <= profile->coldDeciC))) {
        return true;
    }
    return ((a->validMask & BATTERY_VOLTAGE) &&
        (DeltaReached(a->voltageUv, b->voltageUv, config->voltageDeltaUv) ||
        Crossed(a->voltageUv, b->voltageUv, profile->minVoltageUv) ||
        Crossed(a->voltageUv, b->voltageUv, profile->voltageUv))) ||
        ((a->validMask & BATTERY_CURRENT) && DeltaReached(a->currentUa, b->currentUa, config->currentDeltaUa)) ||
        ((a->validMask & BATTERY_CURRENT_AVERAGE) &&
        DeltaReached(a->currentAverageUa, b->currentAverageUa, config->currentDeltaUa)) ||
        ((a->validMask & BATTERY_TEMPERATURE) &&
        DeltaReached(a->temperatureDeciC, b->temperatureDeciC, config->temperatureDeltaDeciC)) ||
        ((a->validMask & BATTERY_REMAINING_CAPACITY) &&
        DeltaReached(a->remainingCapacityUah, b->remainingCapacityUah, config->remainingDeltaUah));
}
