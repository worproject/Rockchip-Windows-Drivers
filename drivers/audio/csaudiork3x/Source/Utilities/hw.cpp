/*++

Copyright (c)  Microsoft Corporation All Rights Reserved

Module Name:

    hw.cpp

Abstract:

    Implementation of Simple Audio Sample HW class. 
    Simple Audio Sample HW has an array for storing mixer and volume settings
    for the topology.
--*/
#include "definitions.h"
#include "hw.h"

BOOL I2SInterrupt(PVOID pHW) {
    CCsAudioRk3xHW* hw = (CCsAudioRk3xHW*)pHW;

    return hw->rk3x_irq();
}

static VOID RkHdmiAudioCallback(
    PVOID CallbackContext,
    PVOID Argument1,
    PVOID Argument2
) {
    UNREFERENCED_PARAMETER(Argument2);

    if (!CallbackContext || !Argument1) {
        return;
    }

    ((CCsAudioRk3xHW*)CallbackContext)->HdmiAudioCalled((PRK_HDMI_AUDIO_MSG)Argument1);
}

//=============================================================================
// CCsAudioRk3xHW
//=============================================================================

//=============================================================================
#pragma code_seg("PAGE")
CCsAudioRk3xHW::CCsAudioRk3xHW(
    _In_ PRKDSP_BUS_INTERFACE     RKdspInterface,
    _In_ WDFDEVICE                wdfDevice
)
: m_ulMux(0),
    m_bDevSpecific(FALSE),
    m_iDevSpecific(0),
    m_uiDevSpecific(0)
/*++

Routine Description:

    Constructor for CsAudioRk3xHW. 

Arguments:

Return Value:

    void

--*/
{
    PAGED_CODE();

#if USERKHW
    TPLG_INFO tplgInfo = { 0 };

    RKdspInterface->GetResources(RKdspInterface->Context, &m_MMIO, &tplgInfo);

    RtlZeroMemory(&this->outputStream, sizeof(this->outputStream));
    RtlZeroMemory(&this->inputStream, sizeof(this->inputStream));

    this->hasHdmiPort = FALSE;
    this->hdmiAudioPort = 0;
    this->hdmiAudioCallback = NULL;
    this->hdmiAudioCallbackObj = NULL;
    KeInitializeSpinLock(&this->hdmiAudioLock);
    RtlZeroMemory(&this->hdmiAudioStatus, sizeof(this->hdmiAudioStatus));
    this->hdmiAudioJackContext = NULL;
    this->hdmiAudioJackNotify = NULL;
    this->hdmiAudioDisplayPresent = FALSE;
    this->hdmiAudioDroppedSize = 0;
    this->hdmiAudioDroppedVersion = 0;
    this->hdmiAudioDroppedType = 0;
    this->hdmiAudioDroppedEld = 0;
    this->hdmiAudioDroppedPort = 0;
    this->hdmiAudioQueryUnanswered = 0;

    m_rkdspInterface = *RKdspInterface;
    m_wdfDevice = wdfDevice;

    this->m_rkdspInterface.RegisterInterrupt(this->m_rkdspInterface.Context, &I2SInterrupt, NULL, this);

    if (tplgInfo.rkTplg && tplgInfo.rkTplgSz > offsetof(RK_TPLG, length)) {
        PRK_TPLG rawSofTplg = (PRK_TPLG)tplgInfo.rkTplg;
        if (rawSofTplg->magic == RKTPLG_MAGIC) {
            RtlCopyMemory(&this->rkTPLG, tplgInfo.rkTplg, min(tplgInfo.rkTplgSz, sizeof(RK_TPLG)));

            // rockchip,hdmi-port is appended at the end of the structure. An
            // older bus driver reports the length of the legacy structure, so
            // the reported size tells whether the field exists. The port is
            // 0 = hdmi0, 1 = hdmi1, 2 = DP0; the value beyond the third port
            // is not a port this driver serves.
            if (tplgInfo.rkTplgSz >= offsetof(RK_TPLG, hdmi_port) + sizeof(UINT32) &&
                this->rkTPLG.hdmi_port <= 2) {
                this->hasHdmiPort = TRUE;
                this->hdmiAudioPort = this->rkTPLG.hdmi_port;
            }
        }
        this->rkTPLG.magic = RKTPLG_MAGIC;
        this->rkTPLG.length = sizeof(RK_TPLG);
    }
#endif
    
    MixerReset();
} // CsAudioRk3xHW
#pragma code_seg()

bool CCsAudioRk3xHW::ResourcesValidated() {
    if (!m_MMIO.Base.Base)
        return false;

    if (!NT_SUCCESS(connectDMA()))
        return false;

    this->isJack = (strcmp(this->rkTPLG.audio_tplg, JACK_TPLG) == 0);

    if (this->isJack) {
        if (!NT_SUCCESS(this->CSAudioAPIInit()))
            return false;
    }
    else if (this->hasHdmiPort && strcmp(this->rkTPLG.audio_tplg, HDMI_TPLG) == 0) {
        // The interface is optional. When the display driver is not present,
        // the endpoint still plays basic audio and reports itself connected.
        this->HdmiAudioInit();
    }

    return true;
}

NTSTATUS CCsAudioRk3xHW::HdmiAudioInit() {
    NTSTATUS status;
    UNICODE_STRING callbackName;
    OBJECT_ATTRIBUTES attributes;
    RK_HDMI_AUDIO_MSG basicStatus;
    KIRQL oldIrql;

    RtlInitUnicodeString(&callbackName, RKHDMIAUDIO_CALLBACK_NAME);
    InitializeObjectAttributes(&attributes,
        &callbackName,
        OBJ_KERNEL_HANDLE | OBJ_OPENIF | OBJ_CASE_INSENSITIVE | OBJ_PERMANENT,
        NULL,
        NULL);

    status = ExCreateCallback(&this->hdmiAudioCallback, &attributes, TRUE, TRUE);
    if (!NT_SUCCESS(status)) {
        DbgPrint("Error creating RkHdmiAudio callback object - 0x%x\n", status);
        return status;
    }

    this->hdmiAudioCallbackObj = ExRegisterCallback(this->hdmiAudioCallback,
        (PCALLBACK_FUNCTION)RkHdmiAudioCallback,
        this);
    if (!this->hdmiAudioCallbackObj) {
        status = STATUS_NO_CALLBACK_ACTIVE;
        DbgPrint("Error registering RkHdmiAudio callback\n");
        ObDereferenceObject(this->hdmiAudioCallback);
        this->hdmiAudioCallback = NULL;
        return status;
    }

    // Until the display driver answers, report the basic playback state so
    // that a query before the first status message returns defined content.
    // Only a successful registration sets this, so a failed init leaves Flags
    // clear.
    RtlZeroMemory(&basicStatus, sizeof(basicStatus));
    basicStatus.Size = (ULONG)sizeof(basicStatus);
    basicStatus.Version = RKHDMIAUDIO_VERSION;
    basicStatus.Type = RKHDMIAUDIO_TYPE_STATUS;
    basicStatus.Port = this->hdmiAudioPort;
    basicStatus.Flags = RKHDMIAUDIO_FLAG_CONNECTED;

    KeAcquireSpinLock(&this->hdmiAudioLock, &oldIrql);
    RtlCopyMemory(&this->hdmiAudioStatus, &basicStatus, sizeof(basicStatus));
    KeReleaseSpinLock(&this->hdmiAudioLock, oldIrql);

    this->HdmiAudioQuery();
    return STATUS_SUCCESS;
}

NTSTATUS CCsAudioRk3xHW::HdmiAudioDeinit() {
    if (this->hdmiAudioDroppedSize || this->hdmiAudioDroppedVersion ||
        this->hdmiAudioDroppedType || this->hdmiAudioDroppedEld ||
        this->hdmiAudioDroppedPort) {
        DbgPrint("HDMI audio messages dropped on port %lu: size %lu, version %lu, type %lu, ELD %lu, other port %lu\n",
            this->hdmiAudioPort,
            (ULONG)this->hdmiAudioDroppedSize,
            (ULONG)this->hdmiAudioDroppedVersion,
            (ULONG)this->hdmiAudioDroppedType,
            (ULONG)this->hdmiAudioDroppedEld,
            (ULONG)this->hdmiAudioDroppedPort);
    }

    if (this->hdmiAudioCallbackObj) {
        ExUnregisterCallback(this->hdmiAudioCallbackObj);
        this->hdmiAudioCallbackObj = NULL;
    }

    if (this->hdmiAudioCallback) {
        ObDereferenceObject(this->hdmiAudioCallback);
        this->hdmiAudioCallback = NULL;
    }

    return STATUS_SUCCESS;
}

void CCsAudioRk3xHW::HdmiAudioQuery() {
    RK_HDMI_AUDIO_MSG msg;

    RtlZeroMemory(&msg, sizeof(msg));
    msg.Size = (ULONG)sizeof(msg);
    msg.Version = RKHDMIAUDIO_VERSION;
    msg.Type = RKHDMIAUDIO_TYPE_QUERY;
    msg.Port = this->hdmiAudioPort;

    ExNotifyCallback(this->hdmiAudioCallback, &msg, NULL);

    // The display driver answers by filling this buffer and setting Type to
    // RKHDMIAUDIO_TYPE_STATUS. Without an answer the endpoint keeps the basic
    // behaviour: it reports itself connected and plays basic audio.
    if (msg.Type == RKHDMIAUDIO_TYPE_STATUS) {
        this->HdmiAudioCalled(&msg);
    }
    else {
        // The audio driver creates the callback object with Create = TRUE, so
        // an existing object only means that this driver set it up. No status
        // proves that a display driver is present, so the endpoint uses the
        // basic connected state until one answers or sends a status message.
        this->hdmiAudioDisplayPresent = FALSE;

        if (InterlockedIncrement(&this->hdmiAudioQueryUnanswered) == 1) {
            DbgPrint("No display driver answered the HDMI audio query for port %lu\n",
                this->hdmiAudioPort);
        }
    }
}

void CCsAudioRk3xHW::HdmiAudioSetJackNotify(_In_opt_ PVOID Context, _In_opt_ PHDMIAUDIO_JACK_NOTIFY Notify) {
    // Called once while the hardware object is created, before the callback
    // object exists, so no lock is needed to publish these two fields.
    this->hdmiAudioJackContext = Context;
    this->hdmiAudioJackNotify = Notify;
}

BOOLEAN CCsAudioRk3xHW::HdmiAudioReady() {
    return (this->hdmiAudioCallback != NULL);
}

BOOLEAN CCsAudioRk3xHW::HdmiAudioDisplayPresent() {
    return this->hdmiAudioDisplayPresent;
}

void CCsAudioRk3xHW::HdmiAudioCalled(PRK_HDMI_AUDIO_MSG Msg) {
    RK_HDMI_AUDIO_MSG localMsg;
    RK_HDMI_AUDIO_MSG previousMsg;
    KIRQL oldIrql;
    BOOLEAN changed;

    if (!Msg) {
        if (InterlockedIncrement(&this->hdmiAudioDroppedSize) == 1) {
            DbgPrint("HDMI audio message dropped on port %lu: no message\n",
                this->hdmiAudioPort);
        }
        return;
    }

    // Size is checked before any other field is read. A shorter message may
    // still carry the fields this driver uses; the rest is treated as absent.
    if (Msg->Size < offsetof(RK_HDMI_AUDIO_MSG, Eld)) {
        if (InterlockedIncrement(&this->hdmiAudioDroppedSize) == 1) {
            DbgPrint("HDMI audio message dropped on port %lu: size %lu\n",
                this->hdmiAudioPort,
                Msg->Size);
        }
        return;
    }

    RtlZeroMemory(&localMsg, sizeof(localMsg));
    RtlCopyMemory(&localMsg, Msg, min(Msg->Size, (ULONG)sizeof(localMsg)));

    if (localMsg.Version != RKHDMIAUDIO_VERSION) {
        if (InterlockedIncrement(&this->hdmiAudioDroppedVersion) == 1) {
            DbgPrint("HDMI audio message dropped on port %lu: version %lu\n",
                this->hdmiAudioPort,
                localMsg.Version);
        }
        return;
    }

    // A query is the normal request this driver sends through the same
    // callback object; the callback receives its own copy and ignores it.
    if (localMsg.Type == RKHDMIAUDIO_TYPE_QUERY) {
        return;
    }

    // Unknown message types are ignored; only status messages update the
    // state. A query is answered by the driver that receives it, not here.
    if (localMsg.Type != RKHDMIAUDIO_TYPE_STATUS) {
        if (InterlockedIncrement(&this->hdmiAudioDroppedType) == 1) {
            DbgPrint("HDMI audio message dropped on port %lu: type %lu\n",
                this->hdmiAudioPort,
                localMsg.Type);
        }
        return;
    }

    // Every registered callback receives every status message, including the
    // ones for the other ports. Only the first one is logged.
    if (localMsg.Port != this->hdmiAudioPort) {
        if (InterlockedIncrement(&this->hdmiAudioDroppedPort) == 1) {
            DbgPrint("HDMI audio message for port %lu ignored on port %lu\n",
                localMsg.Port,
                this->hdmiAudioPort);
        }
        return;
    }

    if (localMsg.EldLength > RKHDMIAUDIO_ELD_MAX) {
        if (InterlockedIncrement(&this->hdmiAudioDroppedEld) == 1) {
            DbgPrint("HDMI audio message dropped on port %lu: ELD length %lu\n",
                this->hdmiAudioPort,
                localMsg.EldLength);
        }
        return;
    }

    KeAcquireSpinLock(&this->hdmiAudioLock, &oldIrql);
    RtlCopyMemory(&previousMsg, &this->hdmiAudioStatus, sizeof(previousMsg));
    RtlCopyMemory(&this->hdmiAudioStatus, &localMsg, sizeof(localMsg));
    this->hdmiAudioDisplayPresent = TRUE;
    KeReleaseSpinLock(&this->hdmiAudioLock, oldIrql);

    // The jack information change event is raised only when the reported
    // state changes. The callback runs outside every driver lock.
    changed = (previousMsg.Flags != localMsg.Flags) ||
        (previousMsg.EldLength != localMsg.EldLength) ||
        (localMsg.EldLength != 0 &&
            !RtlEqualMemory(previousMsg.Eld, localMsg.Eld, localMsg.EldLength)) ||
        !RtlEqualMemory(&previousMsg.ContainerId, &localMsg.ContainerId, sizeof(GUID));

    if (changed && this->hdmiAudioJackNotify) {
        this->hdmiAudioJackNotify(this->hdmiAudioJackContext);
    }
}

void CCsAudioRk3xHW::GetHdmiAudioStatus(_Out_ PRK_HDMI_AUDIO_MSG Msg) {
    KIRQL oldIrql;

    if (!Msg) {
        return;
    }

    KeAcquireSpinLock(&this->hdmiAudioLock, &oldIrql);
    RtlCopyMemory(Msg, &this->hdmiAudioStatus, sizeof(this->hdmiAudioStatus));
    KeReleaseSpinLock(&this->hdmiAudioLock, oldIrql);
}

CCsAudioRk3xHW::~CCsAudioRk3xHW() {
    this->m_rkdspInterface.UnregisterInterrupt(this->m_rkdspInterface.Context);

    this->HdmiAudioDeinit();
    this->CSAudioAPIDeinit();
}

#if USERKHW
static UINT32 read32(PVOID addr) {
    UINT32 ret = READ_REGISTER_ULONG((ULONG *)addr);
    //DbgPrint("Read from %p: 0x%x\n", addr, ret);
    return ret;
}

static void write32(PVOID addr, UINT32 data) {
    WRITE_REGISTER_ULONG((ULONG *)addr, data);
    //DbgPrint("Write to %p: 0x%x\n", addr, data);
}

UINT32 CCsAudioRk3xHW::i2s_read32(UINT32 reg)
{
    return read32(m_MMIO.Base.baseptr + reg);
}

void CCsAudioRk3xHW::i2s_write32(UINT32 reg, UINT32 val)
{
    write32(m_MMIO.Base.baseptr + reg, val);
}

void CCsAudioRk3xHW::i2s_update32(UINT32 reg, UINT32 mask, UINT32 val)
{
    UINT32 tmp = i2s_read32(reg);
    tmp &= ~mask;
    tmp |= val;
    i2s_write32(reg, tmp);
}
#endif

struct rk_stream* CCsAudioRk3xHW::rk_get_stream(eDeviceType deviceType) {
    switch (deviceType) {
    case eOutputDevice:
        return &this->outputStream;
    case eInputDevice:
        return &this->inputStream;
    default:
        return NULL;
    }
}

NTSTATUS CCsAudioRk3xHW::rk3x_init() {
#if USERKHW

    this->m_rkdspInterface.SetDSPPowerState(this->m_rkdspInterface.Context, PowerDeviceD0);
    
    //write defaults
    i2s_write32(I2S_TXCR, 0x7200000f);
    i2s_write32(I2S_RXCR, 0x01c8000f);
    i2s_write32(I2S_CKR, 0x00001f1f);
    i2s_write32(I2S_DMACR, 0x001f0000);
    i2s_write32(I2S_INTCR, 0x01f00000);
    i2s_write32(I2S_TDM_TXCR, 0x00003eff);
    i2s_write32(I2S_TDM_RXCR, 0x00003eff);
    i2s_write32(I2S_CLKDIV, 0x00000707);

    UINT32 clk_trcm = 0 << I2S_CKR_TRCM_SHIFT;
    i2s_update32(I2S_DMACR, I2S_DMACR_TDL_MASK, I2S_DMACR_TDL(16));
    i2s_update32(I2S_DMACR, I2S_DMACR_RDL_MASK, I2S_DMACR_RDL(16));
    i2s_update32(I2S_CKR, I2S_CKR_TRCM_MASK, clk_trcm);

    //Set fmt
    i2s_update32(I2S_CKR, I2S_CKR_MSS_MASK, I2S_CKR_MSS_MASTER); //cbs cfs
    i2s_update32(I2S_CKR,
        I2S_CKR_CKP_MASK | I2S_CKR_TLP_MASK | I2S_CKR_RLP_MASK,
        I2S_CKR_CKP_NORMAL | I2S_CKR_TLP_NORMAL | I2S_CKR_RLP_NORMAL); //nb nf
    i2s_update32(I2S_TXCR,
        I2S_TXCR_IBM_MASK | I2S_TXCR_TFS_MASK | I2S_TXCR_PBM_MASK,
        I2S_TXCR_IBM_NORMAL); //daifmt i2s
    i2s_update32(I2S_RXCR,
        I2S_RXCR_IBM_MASK | I2S_RXCR_TFS_MASK | I2S_RXCR_PBM_MASK,
        I2S_RXCR_IBM_NORMAL); //daifmt i2s

    //Set bclk (bclk = 4, lrclk = 64, fmt = 0xf)
    i2s_update32(I2S_CLKDIV,
        I2S_CLKDIV_TXM_MASK | I2S_CLKDIV_RXM_MASK,
        I2S_CLKDIV_TXM(4) | I2S_CLKDIV_RXM(4));
    i2s_update32(I2S_CKR,
        I2S_CKR_TSD_MASK | I2S_CKR_RSD_MASK,
        I2S_CKR_TSD(64) | I2S_CKR_RSD(64));

    i2s_update32(I2S_TXCR,
        I2S_TXCR_VDW_MASK | I2S_TXCR_CSR_MASK,
        I2S_TXCR_VDW(16));
    i2s_update32(I2S_RXCR,
        I2S_RXCR_VDW_MASK | I2S_RXCR_CSR_MASK,
        I2S_RXCR_VDW(16));

    //set path
    if (this->rkTPLG.i2s_tx_route) {
        i2s_update32(I2S_TXCR,
            I2S_TXCR_PATH_MASK(0),
            I2S_TXCR_PATH(0, (this->rkTPLG.i2s_tx_route >> 12) & 0xf));
        i2s_update32(I2S_TXCR,
            I2S_TXCR_PATH_MASK(1),
            I2S_TXCR_PATH(1, (this->rkTPLG.i2s_tx_route >> 8) & 0xf));
        i2s_update32(I2S_TXCR,
            I2S_TXCR_PATH_MASK(2),
            I2S_TXCR_PATH(2, (this->rkTPLG.i2s_tx_route >> 4) & 0xf));
        i2s_update32(I2S_TXCR,
            I2S_TXCR_PATH_MASK(3),
            I2S_TXCR_PATH(3, (this->rkTPLG.i2s_tx_route >> 0) & 0xf));
    }

    if (this->rkTPLG.i2s_rx_route) {
        i2s_update32(I2S_RXCR,
            I2S_RXCR_PATH_MASK(0),
            I2S_RXCR_PATH(0, (this->rkTPLG.i2s_rx_route >> 12) & 0xf));
        i2s_update32(I2S_RXCR,
            I2S_RXCR_PATH_MASK(1),
            I2S_RXCR_PATH(1, (this->rkTPLG.i2s_rx_route >> 8) & 0xf));
        i2s_update32(I2S_RXCR,
            I2S_RXCR_PATH_MASK(2),
            I2S_RXCR_PATH(2, (this->rkTPLG.i2s_rx_route >> 4) & 0xf));
        i2s_update32(I2S_RXCR,
            I2S_RXCR_PATH_MASK(3),
            I2S_RXCR_PATH(3, (this->rkTPLG.i2s_rx_route >> 0) & 0xf));
    }

    return STATUS_SUCCESS;
#else
    return STATUS_SUCCESS;
#endif
}

NTSTATUS CCsAudioRk3xHW::rk3x_deinit() {
#if USERKHW
    this->m_rkdspInterface.SetDSPPowerState(this->m_rkdspInterface.Context, PowerDeviceD3);

    return STATUS_SUCCESS;
#else
    return STATUS_SUCCESS;
#endif
}

BOOLEAN CCsAudioRk3xHW::rk3x_irq() {
    UINT32 val = i2s_read32(I2S_INTSR);

    if (val & I2S_INTSR_TXUI_ACT) {
        DbgPrint("TX FIFO Underrun\n");
        i2s_update32(I2S_INTCR,
            I2S_INTCR_TXUIC, I2S_INTCR_TXUIC);
        i2s_update32(I2S_INTCR,
            I2S_INTCR_TXUIE_MASK,
            I2S_INTCR_TXUIE(0));
    }

    if (val & I2S_INTSR_RXOI_ACT) {
        DbgPrint("RX FIFO Overrun\n");
        i2s_update32(I2S_INTCR,
            I2S_INTCR_RXOIC, I2S_INTCR_RXOIC);
        i2s_update32(I2S_INTCR,
            I2S_INTCR_RXOIE_MASK,
            I2S_INTCR_RXOIE(0));
    }

    return TRUE;
}

NTSTATUS CCsAudioRk3xHW::rk3x_program_dma(eDeviceType deviceType, PMDL mdl, IPortWaveRTStream *stream, UINT32 byteCount) {
#if USERKHW
    struct rk_stream *i2sStream = rk_get_stream(deviceType);
    if (!i2sStream) {
        return STATUS_INVALID_PARAMETER;
    }

    if (i2sStream->dmaThread) {
        return STATUS_SUCCESS; //already allocated. Return
    }

    int pageCount = stream->GetPhysicalPagesCount(mdl);
    if (pageCount < 1) {
        return STATUS_NO_MEMORY;
    }

    int dmaIndex = 0;
    UINT32 deviceReg = 0;
    switch (deviceType) {
    case eOutputDevice:
        dmaIndex = this->rkTPLG.tx;
        i2sStream->recording = FALSE;
        deviceReg = I2S_TXDR;
        break;
    case eInputDevice:
        dmaIndex = this->rkTPLG.rx;
        i2sStream->recording = TRUE;
        deviceReg = I2S_RXDR;
        break;
    default:
        return STATUS_INVALID_PARAMETER;
    }

    PVOID dmaContext = this->m_DMAInterface.InterfaceHeader.Context;

    i2sStream->bufferBaseAddress = stream->GetPhysicalPageAddress(mdl, 0);
    i2sStream->bufferBytes = byteCount;
    i2sStream->dmaThread = this->m_DMAInterface.GetChannel(dmaContext, dmaIndex);

    if (!i2sStream->dmaThread) {
        return STATUS_UNSUCCESSFUL;
    }

    UINT32 srcAddr;
    UINT32 dstAddr;
    if (i2sStream->recording) {
        srcAddr = this->m_MMIO.PhysAddr.LowPart + deviceReg;
        dstAddr = i2sStream->bufferBaseAddress.LowPart;
    } else {
        srcAddr = i2sStream->bufferBaseAddress.LowPart;
        dstAddr = this->m_MMIO.PhysAddr.LowPart + deviceReg;
    }

    if (!i2sStream->recording) {
        return this->m_DMAInterface.SubmitAudioDMA(
            dmaContext,
            i2sStream->dmaThread,
            i2sStream->recording,
            i2sStream->bufferBaseAddress.LowPart,
            this->m_MMIO.PhysAddr.LowPart + deviceReg,
            byteCount,
            byteCount / 2
        );
    }
    else {
        return this->m_DMAInterface.SubmitAudioDMA(
            dmaContext,
            i2sStream->dmaThread,
            i2sStream->recording,
            this->m_MMIO.PhysAddr.LowPart + deviceReg,
            i2sStream->bufferBaseAddress.LowPart,
            byteCount,
            byteCount / 2
        );
    }
#else
    return STATUS_SUCCESS;
#endif
}

NTSTATUS CCsAudioRk3xHW::rk3x_play(eDeviceType deviceType) {
#if USERKHW
    struct rk_stream* i2sStream = rk_get_stream(deviceType);
    if (!i2sStream) {
        return STATUS_INVALID_PARAMETER;
    }

    if (!i2sStream->dmaThread) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    if (i2sStream->isActive) {
        return STATUS_SUCCESS;
    }

    switch (deviceType) {
    case eOutputDevice:
        i2s_update32(I2S_DMACR, I2S_DMACR_TDE_MASK, I2S_DMACR_TDE(1));
        i2s_update32(I2S_XFER, I2S_XFER_TXS_MASK, I2S_XFER_TXS_START);
        break;
    case eInputDevice:
        i2s_update32(I2S_DMACR, I2S_DMACR_RDE_MASK, I2S_DMACR_RDE(1));
        i2s_update32(I2S_XFER, I2S_XFER_RXS_MASK, I2S_XFER_RXS_START);
        break;
    default:
        return STATUS_INVALID_PARAMETER;
    }
#endif

    i2sStream->isActive = TRUE;

    if (this->isJack) {
        CsAudioArg arg;
        RtlZeroMemory(&arg, sizeof(CsAudioArg));
        arg.argSz = sizeof(CsAudioArg);
        arg.endpointType = GetCSAudioEndpoint(deviceType);
        arg.endpointRequest = CSAudioEndpointStart;
        ExNotifyCallback(this->CSAudioAPICallback, &arg, &CsAudioArg2);
    }
    return STATUS_SUCCESS;
}

NTSTATUS CCsAudioRk3xHW::rk3x_stop(eDeviceType deviceType) {
#if USERKHW
    struct rk_stream* i2sStream = rk_get_stream(deviceType);
    if (!i2sStream) {
        return STATUS_INVALID_PARAMETER;
    }

    if (!i2sStream->isActive) {
        return STATUS_SUCCESS;
    }

    if (!i2sStream->dmaThread) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    if (this->isJack) {
        CsAudioArg arg;
        RtlZeroMemory(&arg, sizeof(CsAudioArg));
        arg.argSz = sizeof(CsAudioArg);
        arg.endpointType = GetCSAudioEndpoint(deviceType);
        arg.endpointRequest = CSAudioEndpointStop;
        ExNotifyCallback(this->CSAudioAPICallback, &arg, &CsAudioArg2);
    }

    switch (deviceType) {
    case eOutputDevice:
        i2s_update32(I2S_DMACR, I2S_DMACR_TDE_MASK, I2S_DMACR_TDE(0));
        i2s_update32(I2S_XFER, I2S_XFER_TXS_MASK, I2S_XFER_TXS_STOP);
        break;
    case eInputDevice:
        i2s_update32(I2S_DMACR, I2S_DMACR_RDE_MASK, I2S_DMACR_RDE(0));
        i2s_update32(I2S_XFER, I2S_XFER_RXS_MASK, I2S_XFER_RXS_STOP);
        break;
    default:
        return STATUS_INVALID_PARAMETER;
    }

    PVOID dmaContext = m_DMAInterface.InterfaceHeader.Context;
    HANDLE dmaThread = i2sStream->dmaThread;

    this->m_DMAInterface.StopDMA(dmaContext, dmaThread);
    this->m_DMAInterface.FreeChannel(dmaContext, dmaThread);

    UINT32 clr = 0;

    switch (deviceType) {
    case eOutputDevice:
        clr = I2S_CLR_TXC;
        break;
    case eInputDevice:
        clr = I2S_CLR_RXC;
        break;
    default:
        return STATUS_INVALID_PARAMETER;
    }

    i2s_update32(I2S_CLR, clr, clr);

    for (int i = 0; i < 10; i++) {
        UINT32 reg = i2s_read32(I2S_CLR);
        if ((reg & clr) == 0){
            break;
        }
        LARGE_INTEGER Interval;
        Interval.QuadPart = -100;
        KeDelayExecutionThread(KernelMode, FALSE, &Interval);
    }

    i2s_update32(I2S_CLR, clr, 0);

    i2sStream->dmaThread = NULL;
    i2sStream->bufferBytes = 0;
    i2sStream->isActive = FALSE;
#endif
    return STATUS_SUCCESS;
}

NTSTATUS CCsAudioRk3xHW::rk3x_current_position(eDeviceType deviceType, UINT32 *linkPos, UINT64 *linearPos) {
#if USERKHW
    struct rk_stream* i2sStream = rk_get_stream(deviceType);
    if (!i2sStream) {
        return STATUS_INVALID_PARAMETER;
    }

    if (!i2sStream->isActive) {
        return STATUS_SUCCESS;
    }

    if (!i2sStream->dmaThread) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    PVOID dmaContext = this->m_DMAInterface.InterfaceHeader.Context;
    UINT32 sourceAddr;
    UINT32 dstAddr;

    this->m_DMAInterface.GetThreadRegisters(
        dmaContext,
        i2sStream->dmaThread,
        NULL,
        &sourceAddr,
        &dstAddr
    );

    UINT32 positionOffset;
    if (i2sStream->recording) {
        positionOffset = dstAddr - i2sStream->bufferBaseAddress.LowPart;
    }
    else {
        positionOffset = sourceAddr - i2sStream->bufferBaseAddress.LowPart;
    }

    if (linkPos)
        *linkPos = positionOffset;
    if (linearPos)
        *linearPos = positionOffset;
#endif
    return STATUS_SUCCESS;
}

//=============================================================================
BOOL
CCsAudioRk3xHW::bGetDevSpecific()
/*++

Routine Description:

  Gets the HW (!) Device Specific info

Arguments:

  N/A

Return Value:

  True or False (in this example).

--*/
{
    return m_bDevSpecific;
} // bGetDevSpecific

//=============================================================================
void
CCsAudioRk3xHW::bSetDevSpecific
(
    _In_  BOOL                bDevSpecific
)
/*++

Routine Description:

  Sets the HW (!) Device Specific info

Arguments:

  fDevSpecific - true or false for this example.

Return Value:

    void

--*/
{
    m_bDevSpecific = bDevSpecific;
} // bSetDevSpecific

//=============================================================================
INT
CCsAudioRk3xHW::iGetDevSpecific()
/*++

Routine Description:

  Gets the HW (!) Device Specific info

Arguments:

  N/A

Return Value:

  int (in this example).

--*/
{
    return m_iDevSpecific;
} // iGetDevSpecific

//=============================================================================
void
CCsAudioRk3xHW::iSetDevSpecific
(
    _In_  INT                 iDevSpecific
)
/*++

Routine Description:

  Sets the HW (!) Device Specific info

Arguments:

  fDevSpecific - true or false for this example.

Return Value:

    void

--*/
{
    m_iDevSpecific = iDevSpecific;
} // iSetDevSpecific

//=============================================================================
UINT
CCsAudioRk3xHW::uiGetDevSpecific()
/*++

Routine Description:

  Gets the HW (!) Device Specific info

Arguments:

  N/A

Return Value:

  UINT (in this example).

--*/
{
    return m_uiDevSpecific;
} // uiGetDevSpecific

//=============================================================================
void
CCsAudioRk3xHW::uiSetDevSpecific
(
    _In_  UINT                uiDevSpecific
)
/*++

Routine Description:

  Sets the HW (!) Device Specific info

Arguments:

  uiDevSpecific - int for this example.

Return Value:

    void

--*/
{
    m_uiDevSpecific = uiDevSpecific;
} // uiSetDevSpecific

//=============================================================================
ULONG                       
CCsAudioRk3xHW::GetMixerMux()
/*++

Routine Description:

  Return the current mux selection

Arguments:

Return Value:

  ULONG

--*/
{
    return m_ulMux;
} // GetMixerMux

//=============================================================================
LONG
CCsAudioRk3xHW::GetMixerPeakMeter
(   
    _In_  ULONG                   ulNode,
    _In_  ULONG                   ulChannel
)
/*++

Routine Description:

  Gets the HW (!) peak meter for Simple Audio Sample.

Arguments:

  ulNode - topology node id

  ulChannel - which channel are we reading?

Return Value:

  LONG - sample peak meter level

--*/
{
    UNREFERENCED_PARAMETER(ulChannel);

    if (ulNode < MAX_TOPOLOGY_NODES)
    {
        return m_PeakMeterControls[ulNode];
    }

    return 0;
} // GetMixerVolume

//=============================================================================
#pragma code_seg("PAGE")
void 
CCsAudioRk3xHW::MixerReset()
/*++

Routine Description:

  Resets the mixer registers.

Arguments:

Return Value:

    void

--*/
{
    PAGED_CODE();

    for (ULONG i=0; i<MAX_TOPOLOGY_NODES; ++i)
    {
        m_PeakMeterControls[i] = PEAKMETER_SIGNED_MAXIMUM/2;
    }
    
    // BUGBUG change this depending on the topology
    m_ulMux = 2;
} // MixerReset
#pragma code_seg()

//=============================================================================
void                        
CCsAudioRk3xHW::SetMixerMux
(
    _In_  ULONG                   ulNode
)
/*++

Routine Description:

  Sets the HW (!) mux selection

Arguments:

  ulNode - topology node id

Return Value:

    void

--*/
{
    m_ulMux = ulNode;
} // SetMixMux
