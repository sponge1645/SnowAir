"""Emit compact UPnP service descriptions for the supported SOAP actions."""
import json
import pathlib

groups = [
    dict(SetAVTransportURI=('InstanceID CurrentURI CurrentURIMetaData',''),
         SetNextAVTransportURI=('InstanceID NextURI NextURIMetaData',''),
         Pause=('InstanceID',''), Seek=('InstanceID Unit Target',''),
         Next=('InstanceID',''), Previous=('InstanceID',''),
         GetTransportSettings=('InstanceID','PlayMode RecQualityMode'),
         SetPlayMode=('InstanceID NewPlayMode',''),
         GetDeviceCapabilities=('InstanceID','PlayMedia RecMedia RecQualityModes'),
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

# Use the UPnP AV state variable names expected by typed control points.
related = dict(
    InstanceID='A_ARG_TYPE_InstanceID', Speed='TransportPlaySpeed',
    Unit='A_ARG_TYPE_SeekMode', Target='A_ARG_TYPE_SeekTarget',
    CurrentURI='AVTransportURI', CurrentURIMetaData='AVTransportURIMetaData',
    NextURI='NextAVTransportURI', NextURIMetaData='NextAVTransportURIMetaData',
    CurrentTransportState='TransportState', CurrentTransportStatus='TransportStatus',
    CurrentSpeed='TransportPlaySpeed', NrTracks='NumberOfTracks',
    MediaDuration='CurrentMediaDuration', PlayMedium='PlaybackStorageMedium',
    RecordMedium='RecordStorageMedium', WriteStatus='RecordMediumWriteStatus',
    Track='CurrentTrack', TrackDuration='CurrentTrackDuration', TrackMetaData='CurrentTrackMetaData',
    TrackURI='CurrentTrackURI', RelTime='RelativeTimePosition', AbsTime='AbsoluteTimePosition',
    RelCount='RelativeCounterPosition', AbsCount='AbsoluteCounterPosition',
    PlayMode='CurrentPlayMode', NewPlayMode='CurrentPlayMode', RecQualityMode='CurrentRecordQualityMode',
    PlayMedia='PossiblePlaybackStorageMedia', RecMedia='PossibleRecordStorageMedia',
    RecQualityModes='PossibleRecordQualityModes', Actions='CurrentTransportActions',
    Channel='A_ARG_TYPE_Channel', Source='SourceProtocolInfo', Sink='SinkProtocolInfo',
    ConnectionIDs='CurrentConnectionIDs', ConnectionID='A_ARG_TYPE_ConnectionID',
    RcsID='A_ARG_TYPE_RcsID', AVTransportID='A_ARG_TYPE_AVTransportID',
    ProtocolInfo='A_ARG_TYPE_ProtocolInfo', PeerConnectionManager='A_ARG_TYPE_ConnectionManager',
    PeerConnectionID='A_ARG_TYPE_ConnectionID', Direction='A_ARG_TYPE_Direction',
    Status='A_ARG_TYPE_ConnectionStatus')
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
                var = 'Volume' if typ=='ui2' else 'Mute' if typ=='boolean' else related.get(f,f)
                variables[var] = typ
                xml += f'<argument><name>{f}</name><direction>{direction}</direction><relatedStateVariable>{var}</relatedStateVariable></argument>'
        xml += '</argumentList></action>'
    xml += '</actionList><serviceStateTable>'
    events = ['SourceProtocolInfo','SinkProtocolInfo','CurrentConnectionIDs'] if 'GetProtocolInfo' in actions else ['LastChange']
    for var in events: variables[var]='string'
    for var,typ in variables.items():
        event = 'yes' if var in events else 'no'
        xml += f'<stateVariable sendEvents="{event}"><name>{var}</name><dataType>{typ}</dataType>'
        options = {'A_ARG_TYPE_SeekMode':['REL_TIME','ABS_TIME'], 'A_ARG_TYPE_Channel':['Master'],
                   'TransportPlaySpeed':['1'], 'CurrentPlayMode':['NORMAL'],
                   'TransportState':['STOPPED','PLAYING','PAUSED_PLAYBACK','NO_MEDIA_PRESENT'],
                   'TransportStatus':['OK','ERROR_OCCURRED'],'A_ARG_TYPE_Direction':['Input'],
                   'A_ARG_TYPE_ConnectionStatus':['OK']}
        if var in options: xml+='<allowedValueList>'+''.join('<allowedValue>'+v+'</allowedValue>' for v in options[var])+'</allowedValueList>'
        if var=='Volume':xml+='<allowedValueRange><minimum>0</minimum><maximum>100</maximum><step>1</step></allowedValueRange>'
        xml += '</stateVariable>'
    return xml+'</serviceStateTable></scpd>'

pathlib.Path('Services.inc').write_text('static const char *scpd[] = {\n'+',\n'.join(json.dumps(description(group)) for group in groups)+'\n};\n')
