#ifndef _RK_ADSP_H_
#define _RK_ADSP_H_

//
// The GUID_RKDSP_BUS_INTERFACE interface GUID
//
// {863DD2AC-5B54-4C57-8487-782F9ADFE8D7}
DEFINE_GUID(GUID_RKDSP_BUS_INTERFACE,
    0x863dd2ac, 0x5b54, 0x4c57, 0x84, 0x87, 0x78, 0x2f, 0x9a, 0xdf, 0xe8, 0xd7);

#define RKTPLG_MAGIC '$RKC'

// HDMI audio interface with the display kernel driver. The callback object is
// shared by ExCreateCallback (Create = TRUE, AllowMultipleCallbacks = TRUE).
#define RKHDMIAUDIO_CALLBACK_NAME L"\\Callback\\RkHdmiAudio"

#define RKHDMIAUDIO_VERSION     1

#define RKHDMIAUDIO_TYPE_STATUS 1
#define RKHDMIAUDIO_TYPE_QUERY  2

#define RKHDMIAUDIO_FLAG_CONNECTED 0x00000001  // EDID is valid
#define RKHDMIAUDIO_FLAG_AUDIO     0x00000002  // sink supports audio
#define RKHDMIAUDIO_FLAG_PKT_OPEN  0x00000004  // audio packet is enabled

#define RKHDMIAUDIO_ELD_MAX 128

// CEA-861 ELD fields used to build the jack sink information. The offsets and
// masks are the same as DRM_ELD_* in Linux include/drm/drm_eld.h.
#define RKHDMIAUDIO_ELD_MNL                 4
#define RKHDMIAUDIO_ELD_MNL_MASK            0x1f
#define RKHDMIAUDIO_ELD_SAD_COUNT_CONN_TYPE 5
#define RKHDMIAUDIO_ELD_SUPPORTS_HDCP       0x01
#define RKHDMIAUDIO_ELD_SUPPORTS_AI         0x02
#define RKHDMIAUDIO_ELD_AUD_SYNCH_DELAY     6
#define RKHDMIAUDIO_ELD_MANUFACTURER_NAME0  16
#define RKHDMIAUDIO_ELD_MANUFACTURER_NAME1  17
#define RKHDMIAUDIO_ELD_PRODUCT_CODE0       18
#define RKHDMIAUDIO_ELD_PRODUCT_CODE1       19
#define RKHDMIAUDIO_ELD_MONITOR_NAME_STRING 20

typedef struct _RK_HDMI_AUDIO_MSG {
    ULONG Size;             // bytes of this message, used before reading any field
    ULONG Version;          // RKHDMIAUDIO_VERSION
    ULONG Type;             // RKHDMIAUDIO_TYPE_*
    ULONG Port;             // 0 = hdmi0, 1 = hdmi1, 2 = DP0
    ULONG Flags;            // RKHDMIAUDIO_FLAG_*
    ULONG EldLength;        // bytes used in Eld
    UCHAR Eld[RKHDMIAUDIO_ELD_MAX];
    GUID  ContainerId;      // zero when unknown
} RK_HDMI_AUDIO_MSG, *PRK_HDMI_AUDIO_MSG;

typedef struct _RK_TPLG {
    UINT32 magic;
    UINT32 length;
    char dma_name[32];
    UINT32 tx;
    UINT32 rx;
    char audio_tplg[32];
    UINT32 i2s_tx_route;
    UINT32 i2s_rx_route;
    UINT32 hdmi_port;       // rockchip,hdmi-port from the bus driver, absent when
                            // rkTplgSz is shorter than this structure
} RK_TPLG, *PRK_TPLG;

typedef struct _TPLG_INFO {
    PVOID rkTplg;
    UINT64 rkTplgSz;
} TPLG_INFO, * PTPLG_INFO;

typedef _Must_inspect_result_ NTSTATUS(*PGET_ADSP_RESOURCES) (_In_ PVOID _context, _Out_ _PCI_BAR* acpBar, PTPLG_INFO tplgInfo);
typedef _Must_inspect_result_ NTSTATUS(*PDSP_SET_POWER_STATE) (_In_ PVOID _context, _In_ DEVICE_POWER_STATE newPowerState);
typedef _Must_inspect_result_ BOOL(*PADSP_INTERRUPT_CALLBACK)(PVOID context);
typedef VOID(*PADSP_DPC_CALLBACK)(PVOID context);
typedef _Must_inspect_result_ NTSTATUS(*PADSP_QUEUE_DPC)(PVOID context);
typedef _Must_inspect_result_ NTSTATUS(*PREGISTER_ADSP_INTERRUPT) (_In_ PVOID _context, _In_ PADSP_INTERRUPT_CALLBACK callback, _In_ PADSP_DPC_CALLBACK dpcCallback, _In_ PVOID callbackContext);
typedef _Must_inspect_result_ NTSTATUS(*PUNREGISTER_ADSP_INTERRUPT) (_In_ PVOID _context);

typedef struct _RKDSP_BUS_INTERFACE
{
    //
    // First we define the standard INTERFACE structure ...
    //
    USHORT                    Size;
    USHORT                    Version;
    PVOID                     Context;
    PINTERFACE_REFERENCE      InterfaceReference;
    PINTERFACE_DEREFERENCE    InterfaceDereference;

    //
    // Then we expand the structure with the ADSP_BUS_INTERFACE stuff.

    PGET_ADSP_RESOURCES           GetResources;
    PDSP_SET_POWER_STATE          SetDSPPowerState;
    PREGISTER_ADSP_INTERRUPT      RegisterInterrupt;
    PUNREGISTER_ADSP_INTERRUPT    UnregisterInterrupt;
    PADSP_QUEUE_DPC               QueueDPCForInterrupt;
} RKDSP_BUS_INTERFACE, * PRKDSP_BUS_INTERFACE;

#endif // _RK_ADSP_H_