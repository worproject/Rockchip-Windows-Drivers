
/*++

Copyright (c) Microsoft Corporation All Rights Reserved

Module Name:

    minitopo.h

Abstract:

    Declaration of topology miniport.
--*/

#ifndef _CSAUDIORK3X_MINTOPO_H_
#define _CSAUDIORK3X_MINTOPO_H_

#include "basetopo.h"

//=============================================================================
// Classes
//=============================================================================

///////////////////////////////////////////////////////////////////////////////
// CMiniportTopology 
//   

class CMiniportTopology : 
    public CMiniportTopologyCsAudioRk3x,
    public IMiniportTopology,
    public CUnknown
{
  private:
    eDeviceType             m_DeviceType;

    union {
        PVOID               m_DeviceContext;
    };

public:
    DECLARE_STD_UNKNOWN();
    CMiniportTopology
    (
        _In_opt_    PUNKNOWN                UnknownOuter,
        _In_        PCFILTER_DESCRIPTOR    *FilterDesc,
        _In_        USHORT                  DeviceMaxChannels,
        _In_        eDeviceType             DeviceType, 
        _In_opt_    PVOID                   DeviceContext
    )
    : CUnknown(UnknownOuter),
      CMiniportTopologyCsAudioRk3x(FilterDesc, DeviceMaxChannels),
      m_DeviceType(DeviceType),
      m_DeviceContext(DeviceContext)
    {
    }

    ~CMiniportTopology();

    IMP_IMiniportTopology;

    NTSTATUS PropertyHandlerJackDescription
    (
        _In_        PPCPROPERTY_REQUEST                         PropertyRequest,
        _In_        ULONG                                       cJackDescriptions,
        _In_reads_(cJackDescriptions) PKSJACK_DESCRIPTION       *JackDescriptions
    );

    NTSTATUS PropertyHandlerJackDescription2
    ( 
        _In_        PPCPROPERTY_REQUEST                         PropertyRequest,
        _In_        ULONG                                       cJackDescriptions,
        _In_reads_(cJackDescriptions) PKSJACK_DESCRIPTION       *JackDescriptions,
        _In_        DWORD                                       JackCapabilities
    );
    
    // HDMI jack state. The topology miniport asks the adapter, which owns the
    // callback object shared with the display driver, and receives a
    // notification when the reported state changes. The property handlers in
    // the filter project use these accessors so they do not depend on the
    // interface message layout.
    BOOLEAN HdmiJackInterfaceAvailable();

    BOOLEAN HdmiJackIsConnected();

    BOOLEAN HdmiJackPresenceDetect();

    VOID HdmiJackGetSinkInfo
    (
        _Out_       PKSJACK_SINK_INFORMATION                    SinkInfo
    );

    VOID HdmiJackGetContainerId
    (
        _Out_       GUID                                       *ContainerId
    );

    VOID JackInfoChanged();

    PVOID GetDeviceContext() { return m_DeviceContext;  }
};

typedef CMiniportTopology *PCMiniportTopology;

#endif // _CSAUDIORK3X_MINTOPO_H_
