"""Emit compact UPnP service descriptions for the supported SOAP actions."""
import json
import pathlib

groups = [
    dict(SetAVTransportURI=('InstanceID CurrentURI CurrentURIMetaData',''),
         Play=('InstanceID Speed',''), Stop=('InstanceID',''),
         GetTransportInfo=('InstanceID','CurrentTransportState CurrentTransportStatus CurrentSpeed'),
         GetMediaInfo=('InstanceID','NrTracks MediaDuration CurrentURI CurrentURIMetaData NextURI NextURIMetaData PlayMedium RecordMedium WriteStatus'),
         GetPositionInfo=('InstanceID','Track TrackDuration TrackMetaData TrackURI RelTime AbsTime RelCount AbsCount'),
         GetCurrentTransportActions=('InstanceID','Actions')),
    dict(GetVolume=('InstanceID Channel','CurrentVolume'),SetVolume=('InstanceID Channel DesiredVolume',''),
         GetMute=('InstanceID Channel','CurrentMute'), SetMute=('InstanceID Channel DesiredMute','')),
    dict(GetProtocolInfo=('','Source Sink'),GetCurrentConnectionIDs=('','ConnectionIDs'),
         GetCurrentConnectionInfo=('ConnectionID','RcsID AVTransportID ProtocolInfo PeerConnectionManager PeerConnectionID Direction Status'))
]

def description(actions):
    variables = {}
    xml = '<scpd xmlns="urn:schemas-upnp-org:service-1-0"><specVersion><major>1</major><minor>0</minor></specVersion><actionList>'
    for name, args in actions.items():
        xml += f'<action><name>{name}</name><argumentList>'
        for direction, fields in zip(('in','out'),args):
            for f in fields.split():
                typ = 'string'
                if f in ('InstanceID','NrTracks','Track'): typ='ui4'
                if f in ('ConnectionID','RcsID','AVTransportID','PeerConnectionID','RelCount','AbsCount'): typ='i4'
                if f.endswith('Volume'): typ='ui2'
                if f.endswith('Mute'): typ='boolean'
                var = 'Volume' if typ=='ui2' else 'Mute' if typ=='boolean' else f
                variables[var] = typ
                xml += f'<argument><name>{f}</name><direction>{direction}</direction><relatedStateVariable>{var}</relatedStateVariable></argument>'
        xml += '</argumentList></action>'
    xml += '</actionList><serviceStateTable>'
    for var,typ in variables.items():
        xml += f'<stateVariable sendEvents="no"><name>{var}</name><dataType>{typ}</dataType>'
        if var=='Volume':xml+='<allowedValueRange><minimum>0</minimum><maximum>100</maximum><step>1</step></allowedValueRange>'
        xml += '</stateVariable>'
    return xml+'</serviceStateTable></scpd>'

pathlib.Path('Services.inc').write_text('static const char *scpd[] = {\n'+',\n'.join(json.dumps(description(group)) for group in groups)+'\n};\n')
