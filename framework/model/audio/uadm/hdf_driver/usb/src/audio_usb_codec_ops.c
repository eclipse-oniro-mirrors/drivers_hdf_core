/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_usb_codec_ops.h"
#include "audio_common.h"
#include "audio_driver_log.h"
#include "audio_usb_linux.h"
#include "audio_usb_mixer.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "osal_mem.h"

#define HDF_LOG_TAG HDF_AUDIO_USB

struct AudioUsbDriver *g_audioUsbDriver = NULL;

int32_t AudioUsbCodecDeviceInit(char *serviceName)
{
    g_audioUsbDriver = GetLinuxAudioUsb(serviceName);
    if (g_audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("audioUsbDriver is NULL.");
        return HDF_ERR_INVALID_OBJECT;
    }

    if (AudioUsbCreateMixer(g_audioUsbDriver, g_audioUsbDriver->ifNum, 0) != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("add controls failed.");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success.");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceRead(uint32_t reg, uint32_t *val)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceWrite(uint32_t reg, uint32_t value)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceHwParams(enum AudioStreamType streamType, uint32_t channels, uint32_t rate, uint32_t format)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceStartup(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceSceneSelect(enum AudioStreamType streamType, enum AudioCategory type)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceUpdateRoute(enum AudioStreamType streamType, enum AudioPortPin descPins)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceStart(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceStop(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDevicePause(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceResume(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceSetVolume(enum AudioStreamType streamType, uint32_t volume)
{
    struct AudioKcontrol *kcontrol;
    struct AudioCtrlElemValue elemValue;
    char volumeFlag[10] = "Volume";
    char playbackFlag[10] = "Playback";
    char captureFlag[10] = "Capture";
    char *stremTypeFlag = NULL;
    int ret;

    if (g_audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("g_audioUsbDriver is empty.");
        return HDF_FAILURE;
    }

    if (DListIsEmpty(&g_audioUsbDriver->controlsList)) {
        AUDIO_DEVICE_LOG_ERR("controls list is empty.");
        return HDF_FAILURE;
    }
    elemValue.value[0] = volume;

    DLIST_FOR_EACH_ENTRY(kcontrol, &g_audioUsbDriver->controlsList, struct AudioKcontrol, list) {
        if (kcontrol == NULL && kcontrol->name == NULL) {
            break;
        }
        if (streamType == AUDIO_RENDER_STREAM) {
            stremTypeFlag = playbackFlag;
        } else {
            stremTypeFlag = captureFlag;
        }
        if (strstr(kcontrol->name, stremTypeFlag) != NULL && strstr(kcontrol->name, volumeFlag) != NULL &&
            kcontrol->Set != NULL) {
            AUDIO_DEVICE_LOG_DEBUG("control name: %s", kcontrol->name);
            ret = kcontrol->Set(kcontrol, &elemValue);
            if (ret != HDF_SUCCESS) {
                AUDIO_DEVICE_LOG_ERR("Set volume failed.");
                return ret;
            }
            break;
        }
    }
    AUDIO_DEVICE_LOG_INFO("Set volume: %d ", volume);
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceGetVolume(enum AudioStreamType streamType, uint32_t *volume)
{
    struct AudioKcontrol *kcontrol;
    struct AudioCtrlElemValue elemValue;
    char volumeFlag[10] = "Volume";
    char playbackFlag[10] = "Playback";
    char captureFlag[10] = "Capture";
    char *stremTypeFlag = NULL;
    int ret;

    if (volume == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null.");
        return HDF_FAILURE;
    }

    if (g_audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("g_audioUsbDriver is empty.");
        return HDF_FAILURE;
    }

    if (DListIsEmpty(&g_audioUsbDriver->controlsList)) {
        AUDIO_DEVICE_LOG_ERR("controls list is empty.");
        return HDF_FAILURE;
    }

    DLIST_FOR_EACH_ENTRY(kcontrol, &g_audioUsbDriver->controlsList, struct AudioKcontrol, list) {
        if (kcontrol == NULL && kcontrol->name == NULL) {
            break;
        }
        if (streamType == AUDIO_RENDER_STREAM) {
            stremTypeFlag = playbackFlag;
        } else {
            stremTypeFlag = captureFlag;
        }

        if (strstr(kcontrol->name, stremTypeFlag) != NULL && strstr(kcontrol->name, volumeFlag) != NULL &&
            kcontrol->Get != NULL) {
            AUDIO_DEVICE_LOG_DEBUG("control name: %s", kcontrol->name);
            ret = kcontrol->Get(kcontrol, &elemValue);
            if (ret != HDF_SUCCESS) {
                AUDIO_DEVICE_LOG_ERR("Get volume failed.");
                return ret;
            }
            break;
        }
    }
    *volume = elemValue.value[0];

    AUDIO_DEVICE_LOG_INFO("volume: %d success", *volume);
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceSetMute(enum AudioStreamType streamType, bool mute)
{
    struct AudioKcontrol *kcontrol;
    struct AudioCtrlElemValue elemValue;
    char muteFlag[10] = "Mute";
    char playbackFlag[10] = "Playback";
    char captureFlag[10] = "Capture";
    char *stremTypeFlag = NULL;
    int ret;

    if (g_audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("g_audioUsbDriver is empty.");
        return HDF_FAILURE;
    }

    if (DListIsEmpty(&g_audioUsbDriver->controlsList)) {
        AUDIO_DEVICE_LOG_ERR("controls list is empty.");
        return HDF_FAILURE;
    }

    elemValue.value[0] = mute;

    DLIST_FOR_EACH_ENTRY(kcontrol, &g_audioUsbDriver->controlsList, struct AudioKcontrol, list) {
        if (kcontrol == NULL && kcontrol->name == NULL) {
            break;
        }
        if (streamType == AUDIO_RENDER_STREAM) {
            stremTypeFlag = playbackFlag;
        } else {
            stremTypeFlag = captureFlag;
        }
        if (strstr(kcontrol->name, stremTypeFlag) != NULL && strstr(kcontrol->name, muteFlag) != NULL &&
            kcontrol->Set != NULL) {
            ret = kcontrol->Set(kcontrol, &elemValue);
            if (ret != HDF_SUCCESS) {
                AUDIO_DEVICE_LOG_ERR("Set mute failed.");
                return ret;
            }
            break;
        }
    }
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceGetMute(enum AudioStreamType streamType, bool *mute)
{
    struct AudioKcontrol *kcontrol;
    struct AudioCtrlElemValue elemValue;
    char muteFlag[10] = "Mute";
    char playbackFlag[10] = "Playback";
    char captureFlag[10] = "Capture";
    char *stremTypeFlag = NULL;
    int ret;

    if (mute == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null.");
        return HDF_FAILURE;
    }

    if (g_audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("g_audioUsbDriver is empty.");
        return HDF_FAILURE;
    }

    if (DListIsEmpty(&g_audioUsbDriver->controlsList)) {
        AUDIO_DEVICE_LOG_ERR("controls list is empty.");
        return HDF_FAILURE;
    }

    DLIST_FOR_EACH_ENTRY(kcontrol, &g_audioUsbDriver->controlsList, struct AudioKcontrol, list) {
        if (kcontrol == NULL && kcontrol->name == NULL) {
            break;
        }
        if (streamType == AUDIO_RENDER_STREAM) {
            stremTypeFlag = playbackFlag;
        } else {
            stremTypeFlag = captureFlag;
        }
        if (strstr(kcontrol->name, stremTypeFlag) != NULL && strstr(kcontrol->name, muteFlag) != NULL &&
            kcontrol->Get != NULL) {
            ret = kcontrol->Get(kcontrol, &elemValue);
            if (ret != HDF_SUCCESS) {
                AUDIO_DEVICE_LOG_ERR("Get mute failed.");
                return ret;
            }
            break;
        }
    }
    *mute = elemValue.value[0];

    AUDIO_DEVICE_LOG_INFO("mute is : %d success", *mute);
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceSetGain(enum AudioStreamType streamType, uint32_t value)
{
    AUDIO_DEVICE_LOG_INFO("not support");
    return HDF_ERR_NOT_SUPPORT;
}

int32_t AudioUsbCodecDeviceGetGain(enum AudioStreamType streamType, uint32_t *value)
{
    AUDIO_DEVICE_LOG_INFO("not support");
    return HDF_ERR_NOT_SUPPORT;
}

int32_t AudioUsbCodecDeviceSetChannelMode(enum AudioStreamType streamType, enum AudioChannelMode value)
{
    AUDIO_DEVICE_LOG_INFO("not support");
    return HDF_ERR_NOT_SUPPORT;
}

int32_t AudioUsbCodecDeviceGetChannelMode(enum AudioStreamType streamType, enum AudioChannelMode *value)
{
    AUDIO_DEVICE_LOG_INFO("not support");
    return HDF_ERR_NOT_SUPPORT;
}

int32_t AudioUsbCodecDeviceGetVolumeThreshold(enum AudioStreamType streamType, uint32_t *min, uint32_t *max)
{
    struct AudioKcontrol *kcontrol;
    struct AudioCtrlElemInfo ctrlElemInfo;
    char volumeFlag[10] = "Volume";
    char playbackFlag[10] = "Playback";
    char captureFlag[10] = "Capture";
    char *stremTypeFlag = NULL;
    int ret;

    if (min == NULL || max == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null.");
        return HDF_FAILURE;
    }

    if (g_audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("g_audioUsbDriver is empty.");
        return HDF_FAILURE;
    }

    if (DListIsEmpty(&g_audioUsbDriver->controlsList)) {
        AUDIO_DEVICE_LOG_ERR("controls list is empty.");
        return HDF_FAILURE;
    }

    DLIST_FOR_EACH_ENTRY(kcontrol, &g_audioUsbDriver->controlsList, struct AudioKcontrol, list) {
        if (kcontrol != NULL && kcontrol->name != NULL) {
            if (streamType == AUDIO_RENDER_STREAM) {
                stremTypeFlag = playbackFlag;
            } else {
                stremTypeFlag = captureFlag;
            }
            if (strstr(kcontrol->name, stremTypeFlag) != NULL && strstr(kcontrol->name, volumeFlag) != NULL &&
                kcontrol->Info != NULL) {
                ret = kcontrol->Info(kcontrol, &ctrlElemInfo);
                if (ret != HDF_SUCCESS) {
                    AUDIO_DEVICE_LOG_ERR("Get volume threshold failed.");
                    return ret;
                }
                break;
            }
        }
    }
    *max = ctrlElemInfo.max;
    *min = ctrlElemInfo.min;

    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceGetGainThreshold(enum AudioStreamType streamType, uint32_t *min, uint32_t *max)
{
    AUDIO_DEVICE_LOG_INFO("not support");
    return HDF_ERR_NOT_SUPPORT;
}

int32_t AudioUsbCodecDeviceShutDown(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbCodecDeviceRelease(void)
{
    struct AudioKcontrol *kcontrol = NULL;
    struct AudioKcontrol *kcontrolTemp = NULL;

    if (g_audioUsbDriver == NULL) {
        return HDF_SUCCESS;
    }

    DLIST_FOR_EACH_ENTRY_SAFE(kcontrol, kcontrolTemp, &g_audioUsbDriver->controlsList, struct AudioKcontrol, list) {
        if (kcontrol == NULL) {
            break;
        }
        DListRemove(&kcontrol->list);
        OsalMemFree(kcontrol->name);
        OsalMemFree(kcontrol);
    }

    g_audioUsbDriver = NULL;

    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}
