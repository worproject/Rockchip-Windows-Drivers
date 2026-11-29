/*++

Copyright (c) Microsoft Corporation All Rights Reserved

Module Name:

    hdmitopo.cpp

Abstract:

    Implementation of topology miniport for the hdmi
--*/

#pragma warning (disable : 4127)

#include "definitions.h"
#include "endpoints.h"
#include "mintopo.h"
#include "hdmitopo.h"
#include "hdmitoptable.h"


#pragma code_seg("PAGE")

// Validates the pin instance of a KSPROPSETID_Jack property. The instance is
// the pin ID; only the physical HDMI output pin has a jack.
static NTSTATUS HdmiJackPinFromRequest(
    _In_ PPCPROPERTY_REQUEST Request,
    _Out_ PULONG PinId
) {
    PAGED_CODE();

    if (Request->InstanceSize < sizeof(ULONG)) {
        return STATUS_INVALID_PARAMETER;
    }

    *PinId = *(PULONG)Request->Instance;
    if (*PinId != KSPIN_TOPO_LINEOUT_DEST) {
        return STATUS_INVALID_PARAMETER;
    }

    return STATUS_SUCCESS;
}

// Checks the output buffer of a jack property. A zero-sized request returns the
// needed size, as the existing jack handlers do.
static NTSTATUS HdmiJackValueSize(
    _In_ PPCPROPERTY_REQUEST Request,
    _In_ ULONG Needed
) {
    PAGED_CODE();

    if (Request->ValueSize == 0) {
        Request->ValueSize = Needed;
        return STATUS_BUFFER_OVERFLOW;
    }

    if (Request->ValueSize < Needed) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    return STATUS_SUCCESS;
}

// Handles KSPROPERTY_JACK_DESCRIPTION. IsConnected follows the display driver
// state only when the interface is present; otherwise the jack is always
// reported as connected, as before.
static NTSTATUS PropertyHandler_HdmiJackDescription(
    _In_ PCMiniportTopology Miniport,
    _In_ PPCPROPERTY_REQUEST Request
) {
    PAGED_CODE();

    NTSTATUS ntStatus;
    ULONG pinId = 0;
    ULONG cbNeeded = sizeof(KSMULTIPLE_ITEM) + sizeof(KSJACK_DESCRIPTION);

    ntStatus = HdmiJackPinFromRequest(Request, &pinId);
    if (!NT_SUCCESS(ntStatus)) {
        return ntStatus;
    }

    if (Request->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        return PropertyHandler_BasicSupport(
            Request,
            KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET,
            VT_ILLEGAL);
    }

    ntStatus = HdmiJackValueSize(Request, cbNeeded);
    if (!NT_SUCCESS(ntStatus)) {
        return ntStatus;
    }

    if (Request->Verb & KSPROPERTY_TYPE_GET) {
        PKSMULTIPLE_ITEM pMI = (PKSMULTIPLE_ITEM)Request->Value;
        PKSJACK_DESCRIPTION pDesc = (PKSJACK_DESCRIPTION)(pMI + 1);

        pMI->Size = cbNeeded;
        pMI->Count = 1;
        RtlCopyMemory(pDesc, &HdmiJackDescBridge, sizeof(KSJACK_DESCRIPTION));
        pDesc->IsConnected = Miniport->HdmiJackIsConnected();

        return STATUS_SUCCESS;
    }

    return STATUS_INVALID_DEVICE_REQUEST;
}

// Handles KSPROPERTY_JACK_DESCRIPTION2. Presence detection is reported only
// when the display driver interface supplies the connection state.
static NTSTATUS PropertyHandler_HdmiJackDescription2(
    _In_ PCMiniportTopology Miniport,
    _In_ PPCPROPERTY_REQUEST Request
) {
    PAGED_CODE();

    NTSTATUS ntStatus;
    ULONG pinId = 0;
    ULONG cbNeeded = sizeof(KSMULTIPLE_ITEM) + sizeof(KSJACK_DESCRIPTION2);

    ntStatus = HdmiJackPinFromRequest(Request, &pinId);
    if (!NT_SUCCESS(ntStatus)) {
        return ntStatus;
    }

    if (Request->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        return PropertyHandler_BasicSupport(
            Request,
            KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET,
            VT_ILLEGAL);
    }

    ntStatus = HdmiJackValueSize(Request, cbNeeded);
    if (!NT_SUCCESS(ntStatus)) {
        return ntStatus;
    }

    if (Request->Verb & KSPROPERTY_TYPE_GET) {
        PKSMULTIPLE_ITEM pMI = (PKSMULTIPLE_ITEM)Request->Value;
        PKSJACK_DESCRIPTION2 pDesc = (PKSJACK_DESCRIPTION2)(pMI + 1);

        pMI->Size = cbNeeded;
        pMI->Count = 1;
        RtlZeroMemory(pDesc, sizeof(KSJACK_DESCRIPTION2));
        pDesc->DeviceStateInfo = 0;
        if (Miniport->HdmiJackPresenceDetect()) {
            pDesc->JackCapabilities = JACKDESC2_PRESENCE_DETECT_CAPABILITY;
        }

        return STATUS_SUCCESS;
    }

    return STATUS_INVALID_DEVICE_REQUEST;
}

// Handles KSPROPERTY_JACK_SINK_INFO.
static NTSTATUS PropertyHandler_HdmiJackSinkInfo(
    _In_ PCMiniportTopology Miniport,
    _In_ PPCPROPERTY_REQUEST Request
) {
    PAGED_CODE();

    NTSTATUS ntStatus;
    ULONG pinId = 0;
    ULONG cbNeeded = sizeof(KSJACK_SINK_INFORMATION);

    ntStatus = HdmiJackPinFromRequest(Request, &pinId);
    if (!NT_SUCCESS(ntStatus)) {
        return ntStatus;
    }

    if (Request->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        return PropertyHandler_BasicSupport(
            Request,
            KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET,
            VT_ILLEGAL);
    }

    ntStatus = HdmiJackValueSize(Request, cbNeeded);
    if (!NT_SUCCESS(ntStatus)) {
        return ntStatus;
    }

    if (Request->Verb & KSPROPERTY_TYPE_GET) {
        Miniport->HdmiJackGetSinkInfo((PKSJACK_SINK_INFORMATION)Request->Value);
        return STATUS_SUCCESS;
    }

    return STATUS_INVALID_DEVICE_REQUEST;
}

// Handles KSPROPERTY_JACK_CONTAINERID. Without the interface the container ID
// is unknown and stays zero.
static NTSTATUS PropertyHandler_HdmiJackContainerId(
    _In_ PCMiniportTopology Miniport,
    _In_ PPCPROPERTY_REQUEST Request
) {
    PAGED_CODE();

    NTSTATUS ntStatus;
    ULONG pinId = 0;
    ULONG cbNeeded = sizeof(GUID);

    ntStatus = HdmiJackPinFromRequest(Request, &pinId);
    if (!NT_SUCCESS(ntStatus)) {
        return ntStatus;
    }

    if (Request->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        return PropertyHandler_BasicSupport(
            Request,
            KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET,
            VT_ILLEGAL);
    }

    ntStatus = HdmiJackValueSize(Request, cbNeeded);
    if (!NT_SUCCESS(ntStatus)) {
        return ntStatus;
    }

    if (Request->Verb & KSPROPERTY_TYPE_GET) {
        Miniport->HdmiJackGetContainerId((GUID*)Request->Value);
        Request->ValueSize = cbNeeded;
        return STATUS_SUCCESS;
    }

    return STATUS_INVALID_DEVICE_REQUEST;
}

//=============================================================================
NTSTATUS
PropertyHandler_HdmiTopoFilter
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

    DPF_ENTER(("[PropertyHandler_HdmiTopoFilter]"));

    // PropertryRequest structure is filled by portcls. 
    // MajorTarget is a pointer to miniport object for miniports.
    //
    NTSTATUS            ntStatus = STATUS_INVALID_DEVICE_REQUEST;
    PCMiniportTopology  pMiniport = (PCMiniportTopology)PropertyRequest->MajorTarget;

    if (IsEqualGUIDAligned(*PropertyRequest->PropertyItem->Set, KSPROPSETID_Jack))
    {
        switch (PropertyRequest->PropertyItem->Id)
        {
        case KSPROPERTY_JACK_DESCRIPTION:
            ntStatus = PropertyHandler_HdmiJackDescription(pMiniport, PropertyRequest);
            break;

        case KSPROPERTY_JACK_DESCRIPTION2:
            ntStatus = PropertyHandler_HdmiJackDescription2(pMiniport, PropertyRequest);
            break;

        case KSPROPERTY_JACK_SINK_INFO:
            ntStatus = PropertyHandler_HdmiJackSinkInfo(pMiniport, PropertyRequest);
            break;

        case KSPROPERTY_JACK_CONTAINERID:
            ntStatus = PropertyHandler_HdmiJackContainerId(pMiniport, PropertyRequest);
            break;

        default:
            DPF(D_TERSE, ("[PropertyHandler_HdmiTopoFilter: unsupported jack property %lu]", PropertyRequest->PropertyItem->Id));
            break;
        }
    }

    return ntStatus;
} // PropertyHandler_HdmiTopoFilter

//=============================================================================
NTSTATUS
PropertyHandler_HdmiTopology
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

    DPF_ENTER(("[PropertyHandler_HdmiTopology]"));

    // PropertryRequest structure is filled by portcls. 
    // MajorTarget is a pointer to miniport object for miniports.
    //
    PCMiniportTopology pMiniport = (PCMiniportTopology)PropertyRequest->MajorTarget;

    return pMiniport->PropertyHandlerGeneric(PropertyRequest);
} // PropertyHandler_HdmiTopology

#pragma code_seg()

//=============================================================================
NTSTATUS
PropertyHandler_HdmiJackEvent
(
    _In_ PPCEVENT_REQUEST      EventRequest
)
/*++

Routine Description:

  Handles KSEVENTSETID_PinCapsChange / KSEVENT_PINCAPS_JACKINFOCHANGE for the
  HDMI output pin. The event list belongs to the topology port, which removes
  its own entries.

Arguments:

  EventRequest -

Return Value:

  NT status code.

--*/
{
    ASSERT(EventRequest);

    PCMiniportTopology pMiniport = (PCMiniportTopology)EventRequest->MajorTarget;

    switch (EventRequest->Verb)
    {
    case PCEVENT_VERB_SUPPORT:
        return STATUS_SUCCESS;

    case PCEVENT_VERB_ADD:
        if (!EventRequest->EventEntry)
        {
            return STATUS_INVALID_PARAMETER;
        }
        pMiniport->AddEventToEventList(EventRequest->EventEntry);
        return STATUS_SUCCESS;

    case PCEVENT_VERB_REMOVE:
        return STATUS_SUCCESS;

    default:
        return STATUS_INVALID_PARAMETER;
    }
} // PropertyHandler_HdmiJackEvent
