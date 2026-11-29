/*++

Copyright (c) Microsoft Corporation All Rights Reserved

Module Name:

    mintopo.cpp

Abstract:

    Implementation of topology miniport.
--*/

#pragma warning (disable : 4127)

#include "definitions.h"
#include "endpoints.h"
#include "minwavert.h"
#include "mintopo.h"
#include "hw.h"

// ELD byte 5, bits 3:2, is the connection type of the sink, the same fields
// as DRM_ELD_CONN_TYPE_* in Linux include/drm/drm_eld.h: 01 is DisplayPort and
// 00 is HDMI. The display driver fills it, so the audio driver needs no other
// description of the link.
#define RKHDMIAUDIO_ELD_CONN_TYPE_MASK 0x0c
#define RKHDMIAUDIO_ELD_CONN_TYPE_DP 0x04

// The port of DP0 (rockchip,hdmi-port = 2). The two HDMI ports keep 0 and 1.
#define RKHDMIAUDIO_PORT_DP0 2

// Adapter common calls this when the display driver reports a changed HDMI or
// DP jack state; the miniport then raises the jack information change event.
static VOID RkHdmiAudioJackNotify(PVOID Context)
{
    ((CMiniportTopology*)Context)->JackInfoChanged();
}

//=============================================================================
#pragma code_seg("PAGE")
NTSTATUS
CreateMiniportTopologyCsAudioRk3x
( 
    _Out_           PUNKNOWN *                              Unknown,
    _In_            REFCLSID,
    _In_opt_        PUNKNOWN                                UnknownOuter,
    _In_            POOL_TYPE                               PoolType, 
    _In_            PUNKNOWN                                UnknownAdapter,
    _In_opt_        PVOID                                   DeviceContext,
    _In_            PENDPOINT_MINIPAIR                      MiniportPair
)
/*++

Routine Description:

    Creates a new topology miniport.

Arguments:

  Unknown - 

  RefclsId -

  PoolType -
  
  UnknownOuter -

  DeviceContext - 
  
  MiniportPair -  

Return Value:

  NT status code.

--*/
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(UnknownAdapter);

    ASSERT(Unknown);
    ASSERT(MiniportPair);

    CMiniportTopology *obj = 
        new (PoolType, MINWAVERT_POOLTAG)
            CMiniportTopology( UnknownOuter,
                               MiniportPair->TopoDescriptor,
                               MiniportPair->DeviceMaxChannels,
                               MiniportPair->DeviceType, 
                               DeviceContext );
    if (NULL == obj)
    {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    
    obj->AddRef();
    *Unknown = reinterpret_cast<IUnknown*>(obj);

    return STATUS_SUCCESS;
} // CreateMiniportTopologyCsAudioRk3x

//=============================================================================
#pragma code_seg("PAGE")
CMiniportTopology::~CMiniportTopology
(
    void
)
/*++

Routine Description:

  Topology miniport destructor

Arguments:

Return Value:

  NT status code.

--*/
{
    PAGED_CODE();

    DPF_ENTER(("[CMiniportTopology::~CMiniportTopology]"));
} // ~CMiniportTopology

//=============================================================================
#pragma code_seg("PAGE")
NTSTATUS
CMiniportTopology::DataRangeIntersection
( 
    _In_        ULONG                   PinId,
    _In_        PKSDATARANGE            ClientDataRange,
    _In_        PKSDATARANGE            MyDataRange,
    _In_        ULONG                   OutputBufferLength,
    _Out_writes_bytes_to_opt_(OutputBufferLength, *ResultantFormatLength)
                PVOID                   ResultantFormat,
    _Out_       PULONG                  ResultantFormatLength 
)
/*++

Routine Description:

  The DataRangeIntersection function determines the highest quality 
  intersection of two data ranges.

Arguments:

  PinId - Pin for which data intersection is being determined. 

  ClientDataRange - Pointer to KSDATARANGE structure which contains the data range 
                    submitted by client in the data range intersection property 
                    request. 

  MyDataRange - Pin's data range to be compared with client's data range. 

  OutputBufferLength - Size of the buffer pointed to by the resultant format 
                       parameter. 

  ResultantFormat - Pointer to value where the resultant format should be 
                    returned. 

  ResultantFormatLength - Actual length of the resultant format that is placed 
                          at ResultantFormat. This should be less than or equal 
                          to OutputBufferLength. 

Return Value:

  NT status code.

--*/
{
    PAGED_CODE();

    return 
        CMiniportTopologyCsAudioRk3x::DataRangeIntersection
        (
            PinId,
            ClientDataRange,
            MyDataRange,
            OutputBufferLength,
            ResultantFormat,
            ResultantFormatLength
        );
} // DataRangeIntersection

//=============================================================================
#pragma code_seg("PAGE")
STDMETHODIMP
CMiniportTopology::GetDescription
( 
    _Out_ PPCFILTER_DESCRIPTOR *  OutFilterDescriptor 
)
/*++

Routine Description:

  The GetDescription function gets a pointer to a filter description. 
  It provides a location to deposit a pointer in miniport's description 
  structure. This is the placeholder for the FromNode or ToNode fields in 
  connections which describe connections to the filter's pins. 

Arguments:

  OutFilterDescriptor - Pointer to the filter description. 

Return Value:

  NT status code.

--*/
{
    PAGED_CODE();

    ASSERT(OutFilterDescriptor);

    return CMiniportTopologyCsAudioRk3x::GetDescription(OutFilterDescriptor);        
} // GetDescription

//=============================================================================
#pragma code_seg("PAGE")
STDMETHODIMP
CMiniportTopology::Init
( 
    _In_ PUNKNOWN                 UnknownAdapter,
    _In_ PRESOURCELIST            ResourceList,
    _In_ PPORTTOPOLOGY            Port_ 
)
/*++

Routine Description:

  The Init function initializes the miniport. Callers of this function 
  should run at IRQL PASSIVE_LEVEL

Arguments:

  UnknownAdapter - A pointer to the Iuknown interface of the adapter object. 

  ResourceList - Pointer to the resource list to be supplied to the miniport 
                 during initialization. The port driver is free to examine the 
                 contents of the ResourceList. The port driver will not be 
                 modify the ResourceList contents. 

  Port - Pointer to the topology port object that is linked with this miniport. 

Return Value:

  NT status code.

--*/
{
    UNREFERENCED_PARAMETER(ResourceList);

    PAGED_CODE();

    ASSERT(UnknownAdapter);
    ASSERT(Port_);

    DPF_ENTER(("[CMiniportTopology::Init]"));

    NTSTATUS                    ntStatus;

    ntStatus = 
        CMiniportTopologyCsAudioRk3x::Init
        (
            UnknownAdapter,
            Port_
        );

    IF_FAILED_ACTION_JUMP(
        ntStatus,
        DPF(D_ERROR, ("Init: CMiniportTopologyCsAudioRk3x::Init failed, 0x%x", ntStatus)),
        Done);

    // Only the "hdmi" topology takes part in the display driver interface. The
    // DP port uses the same topology with rockchip,hdmi-port = 2. The
    // registration adds a reference, released by the adapter on cleanup, so no
    // unregister call is needed here.
    if (m_AdapterCommon)
    {
        BOOLEAN isJack = FALSE;
        char *topology = m_AdapterCommon->GetTopology(&isJack);

        if (!isJack && topology && strcmp(topology, HDMI_TPLG) == 0)
        {
            RK_HDMI_AUDIO_MSG status;
            ULONG reason = m_AdapterCommon->GetHdmiAudioStatus(&status);

            // Register even without a display driver yet: a later status
            // message must raise the jack change event.
            if (reason == HDMIAUDIO_STATUS_AVAILABLE ||
                reason == HDMIAUDIO_STATUS_NO_DISPLAY)
            {
                PUNKNOWN self = NULL;

                if (NT_SUCCESS(this->QueryInterface(IID_IUnknown, (PVOID*)&self)))
                {
                    m_AdapterCommon->RegisterHdmiAudioJackClient(self, this, &RkHdmiAudioJackNotify);
                    self->Release();
                }
            }
        }
    }

Done:
    return ntStatus;
} // Init

//=============================================================================
#pragma code_seg()
BOOLEAN
CMiniportTopology::HdmiJackInterfaceAvailable()
{
    RK_HDMI_AUDIO_MSG status;

    if (!m_AdapterCommon)
    {
        return FALSE;
    }

    return (m_AdapterCommon->GetHdmiAudioStatus(&status) == HDMIAUDIO_STATUS_AVAILABLE) ? TRUE : FALSE;
} // HdmiJackInterfaceAvailable

//=============================================================================
#pragma code_seg()
BOOLEAN
CMiniportTopology::HdmiJackIsConnected()
{
    RK_HDMI_AUDIO_MSG status;

    // Without the interface the jack is always reported as connected, as
    // before.
    if (!m_AdapterCommon ||
        m_AdapterCommon->GetHdmiAudioStatus(&status) != HDMIAUDIO_STATUS_AVAILABLE)
    {
        return TRUE;
    }

    return ((status.Flags & (RKHDMIAUDIO_FLAG_CONNECTED | RKHDMIAUDIO_FLAG_AUDIO)) ==
        (RKHDMIAUDIO_FLAG_CONNECTED | RKHDMIAUDIO_FLAG_AUDIO)) ? TRUE : FALSE;
} // HdmiJackIsConnected

//=============================================================================
#pragma code_seg()
BOOLEAN
CMiniportTopology::HdmiJackPresenceDetect()
{
    return HdmiJackInterfaceAvailable();
} // HdmiJackPresenceDetect

//=============================================================================
#pragma code_seg()
VOID
CMiniportTopology::HdmiJackGetSinkInfo
(
    _Out_ PKSJACK_SINK_INFORMATION SinkInfo
)
{
    RK_HDMI_AUDIO_MSG status;
    ULONG i;
    ULONG nameLength;
    BOOLEAN haveEld = FALSE;
    ULONG reason;

    RtlZeroMemory(SinkInfo, sizeof(*SinkInfo));
    // The fields below read ELD bytes 5, 6, 16..19 and the name from byte 20
    // whatever EldLength says, so clear the local copy first: those bytes stay
    // 0 instead of depending on GetHdmiAudioStatus() clearing the message.
    RtlZeroMemory(&status, sizeof(status));

    reason = HDMIAUDIO_STATUS_NO_HARDWARE;
    if (m_AdapterCommon)
    {
        reason = m_AdapterCommon->GetHdmiAudioStatus(&status);
    }

    // The connection type comes from the ELD the display driver built. Without
    // an ELD, rockchip,hdmi-port decides: the adapter always fills in Port, and
    // port 2 is DP0, so DP0 reports DisplayPort even before a display driver
    // answers. Everything else reports HDMI.
    if (reason == HDMIAUDIO_STATUS_AVAILABLE && status.EldLength != 0)
    {
        haveEld = TRUE;
        SinkInfo->ConnType =
            ((status.Eld[RKHDMIAUDIO_ELD_SAD_COUNT_CONN_TYPE] & RKHDMIAUDIO_ELD_CONN_TYPE_MASK) ==
                RKHDMIAUDIO_ELD_CONN_TYPE_DP) ?
            KSJACK_SINK_CONNECTIONTYPE_DISPLAYPORT : KSJACK_SINK_CONNECTIONTYPE_HDMI;
    }
    else if (status.Port == RKHDMIAUDIO_PORT_DP0)
    {
        SinkInfo->ConnType = KSJACK_SINK_CONNECTIONTYPE_DISPLAYPORT;
    }
    else
    {
        SinkInfo->ConnType = KSJACK_SINK_CONNECTIONTYPE_HDMI;
    }

    if (!haveEld)
    {
        return;
    }

    // Byte 16..19 carry the EDID manufacturer and product code, byte 6 the
    // audio synchronisation delay, byte 5 the AI and HDCP capability bits.
    nameLength = status.Eld[RKHDMIAUDIO_ELD_MNL] & RKHDMIAUDIO_ELD_MNL_MASK;
    if (nameLength > MAX_SINK_DESCRIPTION_NAME_LENGTH)
    {
        nameLength = MAX_SINK_DESCRIPTION_NAME_LENGTH;
    }

    for (i = 0; i < nameLength; i++)
    {
        SinkInfo->SinkDescription[i] = (WCHAR)status.Eld[RKHDMIAUDIO_ELD_MONITOR_NAME_STRING + i];
    }
    SinkInfo->SinkDescriptionLength = (UCHAR)nameLength;

    SinkInfo->ManufacturerId = (WORD)(((WORD)status.Eld[RKHDMIAUDIO_ELD_MANUFACTURER_NAME0] << 8) |
        status.Eld[RKHDMIAUDIO_ELD_MANUFACTURER_NAME1]);
    SinkInfo->ProductId = (WORD)(status.Eld[RKHDMIAUDIO_ELD_PRODUCT_CODE0] |
        ((WORD)status.Eld[RKHDMIAUDIO_ELD_PRODUCT_CODE1] << 8));
    SinkInfo->AudioLatency = (WORD)status.Eld[RKHDMIAUDIO_ELD_AUD_SYNCH_DELAY];
    SinkInfo->HDCPCapable =
        (status.Eld[RKHDMIAUDIO_ELD_SAD_COUNT_CONN_TYPE] & RKHDMIAUDIO_ELD_SUPPORTS_HDCP) ? TRUE : FALSE;
    SinkInfo->AICapable =
        (status.Eld[RKHDMIAUDIO_ELD_SAD_COUNT_CONN_TYPE] & RKHDMIAUDIO_ELD_SUPPORTS_AI) ? TRUE : FALSE;
    // PortId stays zero: the interface message carries no video port LUID.
} // HdmiJackGetSinkInfo

//=============================================================================
#pragma code_seg()
VOID
CMiniportTopology::HdmiJackGetContainerId
(
    _Out_ GUID *ContainerId
)
{
    RK_HDMI_AUDIO_MSG status;

    RtlZeroMemory(ContainerId, sizeof(*ContainerId));

    if (m_AdapterCommon &&
        m_AdapterCommon->GetHdmiAudioStatus(&status) == HDMIAUDIO_STATUS_AVAILABLE)
    {
        *ContainerId = status.ContainerId;
    }
} // HdmiJackGetContainerId

//=============================================================================
#pragma code_seg()
VOID
CMiniportTopology::JackInfoChanged()
{
    // Called from the display driver notification, so this is not pageable.
    if (m_PortEvents)
    {
        GenerateEventList(
            (GUID*)&KSEVENTSETID_PinCapsChange,
            KSEVENT_PINCAPS_JACKINFOCHANGE,
            TRUE,
            KSPIN_TOPO_LINEOUT_DEST,
            FALSE,
            (ULONG)-1);
    }
} // JackInfoChanged

//=============================================================================
#pragma code_seg("PAGE")
STDMETHODIMP
CMiniportTopology::NonDelegatingQueryInterface
( 
    _In_ REFIID                  Interface,
    _COM_Outptr_ PVOID      * Object 
)
/*++

Routine Description:

  QueryInterface for MiniportTopology

Arguments:

  Interface - GUID of the interface

  Object - interface object to be returned.

Return Value:

  NT status code.

--*/
{
    PAGED_CODE();

    ASSERT(Object);

    if (IsEqualGUIDAligned(Interface, IID_IUnknown))
    {
        *Object = PVOID(PUNKNOWN(this));
    }
    else if (IsEqualGUIDAligned(Interface, IID_IMiniport))
    {
        *Object = PVOID(PMINIPORT(this));
    }
    else if (IsEqualGUIDAligned(Interface, IID_IMiniportTopology))
    {
        *Object = PVOID(PMINIPORTTOPOLOGY(this));
    }
    else
    {
        *Object = NULL;
    }

    if (*Object)
    {
        // We reference the interface for the caller.
        PUNKNOWN(*Object)->AddRef();
        return(STATUS_SUCCESS);
    }

    return(STATUS_INVALID_PARAMETER);
} // NonDelegatingQueryInterface

//=============================================================================
#pragma code_seg("PAGE")
NTSTATUS
CMiniportTopology::PropertyHandlerJackDescription
( 
    _In_        PPCPROPERTY_REQUEST                      PropertyRequest,
    _In_        ULONG                                    cJackDescriptions,
    _In_reads_(cJackDescriptions) PKSJACK_DESCRIPTION *  JackDescriptions
)
/*++

Routine Description:

  Handles ( KSPROPSETID_Jack, KSPROPERTY_JACK_DESCRIPTION )

Arguments:

  PropertyRequest       - 
  cJackDescriptions     - # of elements in the jack descriptions array. 
  JackDescriptions      - Array of jack descriptions pointers. 

Return Value:

  NT status code.

--*/
{
    PAGED_CODE();

    ASSERT(PropertyRequest);

    DPF_ENTER(("[PropertyHandlerJackDescription]"));

    NTSTATUS ntStatus = STATUS_INVALID_DEVICE_REQUEST;
    ULONG    nPinId = (ULONG)-1;

    if (PropertyRequest->InstanceSize >= sizeof(ULONG))
    {
        nPinId = *(PULONG(PropertyRequest->Instance));

        if ((nPinId < cJackDescriptions) && (JackDescriptions[nPinId] != NULL))
        {
            if (PropertyRequest->Verb & KSPROPERTY_TYPE_BASICSUPPORT)
            {
                ntStatus = 
                    PropertyHandler_BasicSupport
                    (
                        PropertyRequest,
                        KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET,
                        VT_ILLEGAL
                    );
            }
            else
            {
                ULONG cbNeeded = sizeof(KSMULTIPLE_ITEM) + sizeof(KSJACK_DESCRIPTION);

                if (PropertyRequest->ValueSize == 0)
                {
                    PropertyRequest->ValueSize = cbNeeded;
                    ntStatus = STATUS_BUFFER_OVERFLOW;
                }
                else if (PropertyRequest->ValueSize < cbNeeded)
                {
                    ntStatus = STATUS_BUFFER_TOO_SMALL;
                }
                else
                {
                    if (PropertyRequest->Verb & KSPROPERTY_TYPE_GET)
                    {
                        PKSMULTIPLE_ITEM pMI = (PKSMULTIPLE_ITEM)PropertyRequest->Value;
                        PKSJACK_DESCRIPTION pDesc = (PKSJACK_DESCRIPTION)(pMI+1);

                        pMI->Size = cbNeeded;
                        pMI->Count = 1;

                        RtlCopyMemory(pDesc, JackDescriptions[nPinId], sizeof(KSJACK_DESCRIPTION));
                        ntStatus = STATUS_SUCCESS;
                    }
                }
            }
        }
    }

    return ntStatus;
}

//=============================================================================
#pragma code_seg("PAGE")
NTSTATUS
CMiniportTopology::PropertyHandlerJackDescription2
( 
    _In_        PPCPROPERTY_REQUEST                      PropertyRequest,
    _In_        ULONG                                    cJackDescriptions,
    _In_reads_(cJackDescriptions) PKSJACK_DESCRIPTION *  JackDescriptions,
    _In_        DWORD                                    JackCapabilities
)
/*++

Routine Description:

  Handles ( KSPROPSETID_Jack, KSPROPERTY_JACK_DESCRIPTION2 )

Arguments:

  PropertyRequest       - 
  cJackDescriptions     - # of elements in the jack descriptions array. 
  JackDescriptions      - Array of jack descriptions pointers. 
  JackCapabilities      - Jack capabilities flags.

Return Value:

  NT status code.

--*/
{
    PAGED_CODE();

    ASSERT(PropertyRequest);

    DPF_ENTER(("[PropertyHandlerJackDescription2]"));

    NTSTATUS ntStatus = STATUS_INVALID_DEVICE_REQUEST;
    ULONG    nPinId = (ULONG)-1;

    if (PropertyRequest->InstanceSize >= sizeof(ULONG))
    {
        nPinId = *(PULONG(PropertyRequest->Instance));

        if ((nPinId < cJackDescriptions) && (JackDescriptions[nPinId] != NULL))
        {
            if (PropertyRequest->Verb & KSPROPERTY_TYPE_BASICSUPPORT)
            {
                ntStatus = 
                    PropertyHandler_BasicSupport
                    (
                        PropertyRequest,
                        KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET,
                        VT_ILLEGAL
                    );
            }
            else
            {
                ULONG cbNeeded = sizeof(KSMULTIPLE_ITEM) + sizeof(KSJACK_DESCRIPTION2);

                if (PropertyRequest->ValueSize == 0)
                {
                    PropertyRequest->ValueSize = cbNeeded;
                    ntStatus = STATUS_BUFFER_OVERFLOW;
                }
                else if (PropertyRequest->ValueSize < cbNeeded)
                {
                    ntStatus = STATUS_BUFFER_TOO_SMALL;
                }
                else
                {
                    if (PropertyRequest->Verb & KSPROPERTY_TYPE_GET)
                    {
                        PKSMULTIPLE_ITEM pMI = (PKSMULTIPLE_ITEM)PropertyRequest->Value;
                        PKSJACK_DESCRIPTION2 pDesc = (PKSJACK_DESCRIPTION2)(pMI+1);

                        pMI->Size = cbNeeded;
                        pMI->Count = 1;
                        
                        RtlZeroMemory(pDesc, sizeof(KSJACK_DESCRIPTION2));

                        //
                        // Specifies the lower 16 bits of the DWORD parameter. This parameter indicates whether 
                        // the jack is currently active, streaming, idle, or hardware not ready.
                        //
                        pDesc->DeviceStateInfo = 0;

                        //
                        // From MSDN:
                        // "If an audio device lacks jack presence detection, the IsConnected member of
                        // the KSJACK_DESCRIPTION structure must always be set to TRUE. To remove the 
                        // ambiguity that results from this dual meaning of the TRUE value for IsConnected, 
                        // a client application can call IKsJackDescription2::GetJackDescription2 to read 
                        // the JackCapabilities flag of the KSJACK_DESCRIPTION2 structure. If this flag has
                        // the JACKDESC2_PRESENCE_DETECT_CAPABILITY bit set, it indicates that the endpoint 
                        // does in fact support jack presence detection. In that case, the return value of 
                        // the IsConnected member can be interpreted to accurately reflect the insertion status
                        // of the jack."
                        //
                        // Bit definitions:
                        // 0x00000001 - JACKDESC2_PRESENCE_DETECT_CAPABILITY
                        // 0x00000002 - JACKDESC2_DYNAMIC_FORMAT_CHANGE_CAPABILITY 
                        //
                        pDesc->JackCapabilities = JackCapabilities;

                        ntStatus = STATUS_SUCCESS;
                    }
                }
            }
        }
    }

    return ntStatus;
}

//=============================================================================
#pragma code_seg("PAGE")
NTSTATUS
PropertyHandler_Topology
( 
    _In_ PPCPROPERTY_REQUEST      PropertyRequest 
)
/*++

Routine Description:

  Redirects property request to miniport object

Arguments:

  PropertyRequest - 

Return Value:

  NT status code.

--*/
{
    PAGED_CODE();

    ASSERT(PropertyRequest);

    DPF_ENTER(("[PropertyHandler_Topology]"));

    // PropertryRequest structure is filled by portcls. 
    // MajorTarget is a pointer to miniport object for miniports.
    //
    return 
        ((PCMiniportTopology)
        (PropertyRequest->MajorTarget))->PropertyHandlerGeneric
                    (
                        PropertyRequest
                    );
} // PropertyHandler_Topology
