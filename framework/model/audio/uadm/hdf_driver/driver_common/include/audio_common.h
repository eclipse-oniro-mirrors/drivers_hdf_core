/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef AUDIO_COMMON_H
#define AUDIO_COMMON_H

#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "hdf_log.h"

#define I2C_REG_LEN        1
#define I2C_REG_MSGLEN     3
#define I2C_MSG_NUM        2
#define I2C_MSG_BUF_SIZE_1 1
#define I2C_MSG_BUF_SIZE_2 2

#define COMM_SHIFT_8BIT          8
#define COMM_MASK_FF             0xFF
#define COMM_WAIT_TIMES          10 // ms
#define MAX_DEVICE_NAME_LEN      64
#define MAX_RATE_COUNT           20
#define MAX_DEVICE_FORMATE_COUNT 20

enum AudioHdiCtlEnum {
    AUDIODRV_CTL_IOCTL_INIT,
    AUDIODRV_CTL_IOCTL_STARTUP,
    AUDIODRV_CTL_IOCTL_SCENESELECT,
    AUDIODRV_CTL_IOCTL_UPDATE_ROUTE,
    AUDIODRV_CTL_IOCTL_HARDWARE_PARAMS,
    AUDIODRV_CTL_IOCTL_PREPARE,
    AUDIODRV_CTL_IOCTL_START,
    AUDIODRV_CTL_IOCTL_STOP,
    AUDIODRV_CTL_IOCTL_PAUSE,
    AUDIODRV_CTL_IOCTL_RESUME,
    AUDIODRV_CTL_IOCTL_POINTER,
    AUDIODRV_CTL_IOCTL_READ,
    AUDIODRV_CTL_IOCTL_WRITE,
    AUDIODRV_CTL_IOCTL_BUFFER_ALLOC,
    AUDIODRV_CTL_IOCTL_BUFFER_FREE,
    AUDIODRV_CTL_IOCTL_GET_VOLUME_THRESHOLD,
    AUDIODRV_CTL_IOCTL_SET_VOLUME,
    AUDIODRV_CTL_IOCTL_GET_VOLUME,
    AUDIODRV_CTL_IOCTL_SET_MUTE,
    AUDIODRV_CTL_IOCTL_GET_MUTE,
    AUDIODRV_CTL_IOCTL_GET_GAIN_THRESHOLD,
    AUDIODRV_CTL_IOCTL_SET_GAIN,
    AUDIODRV_CTL_IOCTL_GET_GAIN,
    AUDIODRV_CTL_IOCTL_SET_CHANNELMODE,
    AUDIODRV_CTL_IOCTL_GET_CHANNELMODE,
    AUDIODRV_CTL_IOCTL_SHOUTDOWN,
    AUDIODRV_CTL_IOCTL_RELEASE,
    AUDIODRV_CTL_IOCTL_DSP_DECODE,
    AUDIODRV_CTL_IOCTL_DSP_ENCODE,
    AUDIODRV_CTL_IOCTL_DSP_EQUALIZER
};

enum AudioStreamType {
    AUDIO_CAPTURE_STREAM = 0,
    AUDIO_RENDER_STREAM,
};

enum AudioFormat {
    AUDIO_FORMAT_TYPE_PCM_8_BIT = 0x1u,       /**< audio 8-bit PCM */
    AUDIO_FORMAT_TYPE_PCM_16_BIT = 0x2u,      /**< audio16-bit PCM */
    AUDIO_FORMAT_TYPE_PCM_24_BIT = 0x3u,      /**< audio 24-bit PCM */
    AUDIO_FORMAT_TYPE_PCM_32_BIT = 0x4u,      /**< audio 32-bit PCM */
    AUDIO_FORMAT_TYPE_AAC_MAIN = 0x1000001u,  /**< audio AAC main */
    AUDIO_FORMAT_TYPE_AAC_LC = 0x1000002u,    /**< audio AAC LC */
    AUDIO_FORMAT_TYPE_AAC_LD = 0x1000003u,    /**< audio AAC LD */
    AUDIO_FORMAT_TYPE_AAC_ELD = 0x1000004u,   /**< audio AAC ELD */
    AUDIO_FORMAT_TYPE_AAC_HE_V1 = 0x1000005u, /**< audio AAC HE_V1 */
    AUDIO_FORMAT_TYPE_AAC_HE_V2 = 0x1000006u, /**< audio AAC HE_V2 */
    AUDIO_FORMAT_TYPE_G711A = 0x2000001u,     /**< audio G711A */
    AUDIO_FORMAT_TYPE_G711U = 0x2000002u,     /**< audio G711u */
    AUDIO_FORMAT_TYPE_G726 = 0x2000003u,      /**< audio G726 */
};

typedef enum {
    AUDIO_SAMPLE_RATE_8000 = 8000,     /* 8kHz sample_rate */
    AUDIO_SAMPLE_RATE_12000 = 12000,   /* 12kHz sample_rate */
    AUDIO_SAMPLE_RATE_11025 = 11025,   /* 11.025kHz sample_rate */
    AUDIO_SAMPLE_RATE_16000 = 16000,   /* 16kHz sample_rate */
    AUDIO_SAMPLE_RATE_22050 = 22050,   /* 22.050kHz sample_rate */
    AUDIO_SAMPLE_RATE_24000 = 24000,   /* 24kHz sample_rate */
    AUDIO_SAMPLE_RATE_32000 = 32000,   /* 32kHz sample_rate */
    AUDIO_SAMPLE_RATE_44100 = 44100,   /* 44.1kHz sample_rate */
    AUDIO_SAMPLE_RATE_48000 = 48000,   /* 48kHz sample_rate */
    AUDIO_SAMPLE_RATE_64000 = 64000,   /* 64kHz sample_rate */
    AUDIO_SAMPLE_RATE_96000 = 96000,   /* 96kHz sample_rate */
    AUDIO_SAMPLE_RATE_176400 = 176400, /* 176.4kHz sample_rate */
    AUDIO_SAMPLE_RATE_192000 = 192000, /* 192kHz sample_rate */
    AUDIO_SAMPLE_RATE_BUTT,
} AudioSampleRate;

enum AuidoBitWidth {
    BIT_WIDTH8 = 8,   /* 8 bit witdth */
    BIT_WIDTH16 = 16, /* 16 bit witdth */
    BIT_WIDTH18 = 18, /* 18 bit witdth */
    BIT_WIDTH20 = 20, /* 20 bit witdth */
    BIT_WIDTH24 = 24, /* 24 bit witdth */
    BIT_WIDTH32 = 32, /* 32 bit witdth */
};

enum AudioChannelMode {
    AUDIO_CHANNEL_NORMAL = 0, /**< Normal mode. No processing is required. */
    AUDIO_CHANNEL_BOTH_LEFT,  /**< Two left channels */
    AUDIO_CHANNEL_BOTH_RIGHT, /**< Two right channels */
    AUDIO_CHANNEL_EXCHANGE,   /**< Data exchange between the left and right channels. The left channel takes the audio
                               * stream of the right channel, and the right channel takes that of the left channel.
                               */
    AUDIO_CHANNEL_MIX,        /**< Mix of streams of the left and right channels */
    AUDIO_CHANNEL_LEFT_MUTE,  /**< Left channel muted. The stream of the right channel is output. */
    AUDIO_CHANNEL_RIGHT_MUTE, /**< Right channel muted. The stream of the left channel is output. */
    AUDIO_CHANNEL_BOTH_MUTE,  /**< Both left and right channels muted */
};

enum AudioPortPin {
    PIN_NONE = 0x0u,               /**< Invalid pin */
    PIN_OUT_SPEAKER = 0x1u,        /**< Speaker output pin */
    PIN_OUT_HEADSET = 0x2u,        /**< Wired headset pin for output */
    PIN_OUT_LINEOUT = 0x4u,        /**< Line-out pin */
    PIN_OUT_HDMI = 0x8u,           /**< HDMI output pin */
    PIN_OUT_USB = 0x10u,           /**< USB output pin */
    PIN_OUT_USB_EXT = 0x20u,       /**< Extended USB output pin*/
    PIN_OUT_EARPIECE = 0x30u,      /**< Earpiece output pin */
    PIN_OUT_BLUETOOTH_SCO = 0x40u, /**< Bluetooth SCO output pin */
    PIN_OUT_DAUDIO_DEFAULT = 0x80u,
    PIN_OUT_HEADPHONE = 0x100u,                /**< Wired headphone output pin*/
    PIN_OUT_USB_HEADSET = 0x200u,              /**< ARM USB out pin */
    PIN_IN_MIC = 0x8000001u,                   /**< Microphone input pin */
    PIN_IN_HS_MIC = 0x8000002u,                /**< Wired headset microphone pin for input */
    PIN_IN_LINEIN = 0x8000004u,                /**< Line-in pin */
    PIN_IN_USB_EXT = 0x8000008u,               /**< Extended USB input pin*/
    PIN_IN_BLUETOOTH_SCO_HEADSET = 0x8000010u, /**< Bluetooth SCO headset input pin */
    PIN_IN_USB_HEADSET = 0x8000040u,           /**< ARM USB input pin */
};

struct I2cTransferParam {
    uint16_t i2cDevAddr;
    uint16_t i2cBusNumber;
    uint16_t i2cRegDataLen; // default 16 bit
};

struct AudioAddrConfig {
    uint32_t addr;
    uint32_t value;
};

typedef enum AudioEventType {
    HDF_AUDIO_DEVICE_ADD = 0x1,
    HDF_AUDIO_DEVICE_REMOVE = 0x2,
    HDF_AUDIO_LOAD_SUCCESS = 0x3,
    HDF_AUDIO_LOAD_FAILURE = 0x4,
    HDF_AUDIO_UNLOAD = 0x5,
    HDF_AUDIO_SERVICE_VALID = 0x7,
    HDF_AUDIO_SERVICE_INVALID = 0x8,
    HDF_AUDIO_CAPTURE_THRESHOLD = 0x9,
    HDF_AUDIO_EVENT_UNKOWN,
} EVENT_TYPE;

typedef enum AudioDeviceType {
    HDF_AUDIO_LINEOUT = 0x1,
    HDF_AUDIO_HEADPHONE = 0x2,
    HDF_AUDIO_HEADSET = 0x4,
    HDF_AUDIO_USB_HEADSET = 0x8,
    HDF_AUDIO_USB_HEADPHONE = 0x10,
    HDF_AUDIO_USBA_HEADSET = 0x20,
    HDF_AUDIO_USBA_HEADPHONE = 0x40,
    HDF_AUDIO_PRIMARY_DEVICE = 0x80,
    HDF_AUDIO_USB_DEVICE = 0x100,
    HDF_AUDIO_A2DP_DEVICE = 0x200,
    HDF_AUDIO_HDMI_DEVICE = 0x400,
    HDF_AUDIO_DEVICE_UNKOWN,
} DEVICE_TYPE;

enum AudioCategory {
    AUDIO_IN_MEDIA = 0,
    AUDIO_IN_COMMUNICATION = 1,
    AUDIO_IN_RINGTONE = 2,
    AUDIO_IN_CALL = 3,
    AUDIO_MMAP_NOIRQ = 4,
    AUDIO_OFFLOAD = 5,
    AUDIO_MULTI_CHANNEL = 6,
    AUDIO_DP = 7,
    AUDIO_MMAP_VOIP = 8,
    AUDIO_IN_NAVIGATION = 9,
    AUDIO_DIRECT = 10,
    AUDIO_TTS = 11,
};

struct AudioCardInfo {
    char cardName[MAX_DEVICE_NAME_LEN];
    char dmaName[MAX_DEVICE_NAME_LEN];
    char daiName[MAX_DEVICE_NAME_LEN];
    char codecName[MAX_DEVICE_NAME_LEN];
};

struct AudioDevFormat {
    uint32_t devPcmFormat;
    uint32_t devChannls;
    uint32_t devRateCount;
    uint32_t devRate[MAX_RATE_COUNT];
};

struct AudioDeviceDescription {
    bool supportRender;
    bool supportCapture;
    uint32_t renderFormatCount;
    uint32_t captureFormatCount;
    struct AudioDevFormat *renderDevFormat;
    struct AudioDevFormat *captureDevFormat;
};

struct AudioEvent {
    EVENT_TYPE eventType;
    DEVICE_TYPE deviceType;
    struct AudioCardInfo *audioCardInfo;
    struct AudioDeviceDescription *deviceDescription;
};

struct RegValue {
    uint32_t reg;
    uint32_t value;
};

struct DeviceDispCmdHandleList {
    enum AudioHdiCtlEnum cmd;
    int32_t (*func)(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply);
};

struct IAudioDeviceDetectService {
    struct IDeviceIoService ioService;
    int32_t (*ReportEventService)(struct AudioEvent *audioEvent);
};

int32_t AudioDriverLoad(char *serviceName);
int32_t AudioDriverUnload(char *serviceName);

int32_t AudioI2cTransfer(struct I2cTransferParam *i2cTransferParam, struct AudioAddrConfig *regAttr, uint16_t rwFlag);
bool AudioDmaTransferStatusIsNormal(
    uint64_t *readBufOffSet, uint64_t *writeBufOffSet, uint32_t *trafCompCount, enum AudioStreamType streamType);

#endif
