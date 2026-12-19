"""Exercise the real SSDP/HTTP/PCM path with local sockets and a memory sink."""
import http.client
import http.server
import os
import queue
import time
from pathlib import Path
import select
import socket
import struct
import subprocess
import tempfile
import threading
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape

name = 'Музыка & Mac · UPnP / DLNA'
samples = list(range(-2100, 2100))  # multiple output buffers and an uneven tail
pcm = struct.pack('<4200h', *samples)
wave = struct.pack('<4sI4s4sIHHIIHH4sI', b'RIFF', 0xffffffff, b'WAVE', b'fmt ', 16,
                   1, 2, 44100, 176400, 4, 16, b'data', 0xffffffff - 36)

notifications = queue.Queue()
ranged = threading.Event()
pieces = queue.Queue()
ack = queue.Queue()

class Stream(http.server.BaseHTTPRequestHandler):
    def do_NOTIFY(self):
        body = self.rfile.read(int(self.headers['Content-Length']))
        notifications.put((self.headers, ET.fromstring(body)))
        self.send_response(200)
        self.end_headers()

    def do_GET(self):
        raw = self.path.startswith('/l16/')
        data = struct.pack('>4200h', *samples) if raw else wave + pcm
        if self.path.startswith('/tone.') or self.path == '/long':
            if self.path == '/long':
                data = bytearray(wave + pcm * 105)
                struct.pack_into('<I',data,4,len(data)-8)
                struct.pack_into('<I',data,40,len(data)-44)
            else:
                data = Path('samples',self.path[1:]).read_bytes()
            start = 0
            if 'Range' in self.headers:
                start = int(self.headers['Range'].split('=')[1].split('-')[0])
                ranged.set()
            self.send_response(206 if start else 200)
            if start:
                self.send_header('Content-Range',f'bytes {start}-{len(data)-1}/{len(data)}')
            self.send_header('Accept-Ranges','bytes')
            self.send_header('Content-Length',str(len(data)-start))
            self.end_headers()
            try: self.wfile.write(data[start:])
            except (ConnectionResetError, BrokenPipeError): pass
            return
        if self.path == '/jitter':
            self.send_response(200)
            self.send_header('Content-Type','audio/wav')
            self.end_headers()
            self.wfile.write(wave)
            while True:
                data=pieces.get(timeout=5)
                if not data: return
                self.wfile.write(data)
                ack.put(True)
        if self.path == '/live':
            self.send_response(200)
            self.end_headers()
            self.wfile.write(wave + pcm * 10)
            self.connection.settimeout(5)
            try: self.connection.recv(1)
            except ConnectionResetError: pass
            return
        self.send_response(200)
        self.send_header('Content-Type', 'audio/L16;rate=44100;channels=2' if raw else 'audio/vnd.wave;codec=1')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        for i in range(0, len(data), 17):
            self.wfile.write(data[i:i+17])

def check(proc, source):
    global port
    assert select.select([proc.stderr], [], [], 5)[0]
    first = proc.stderr.readline()
    assert b'UPnP ready' in first, first
    port = int(first.split()[-1])
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as udp:
        udp.settimeout(4)
        udp.sendto(b'M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: "ssdp:discover"\r\nMX: 2\r\nST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n',('127.0.0.1',1900))
        assert f'http://127.0.0.1:{port}/device.xml'.encode() in udp.recv(4096)
    def http_request(method, path, body=b'', headers={}, expected=200):
        conn=http.client.HTTPConnection('127.0.0.1',port,timeout=3)
        conn.request(method,path,body,headers)
        response=conn.getresponse()
        xml=response.read()
        conn.close()
        assert response.status==expected,(response.status,xml)
        return ET.fromstring(xml) if xml else response.headers
    doc=http_request('GET','/device.xml')
    assert doc.findtext('.//{*}friendlyName')==name
    for path in doc.findall('.//{*}SCPDURL'):
        assert http_request('GET',path.text).findall('.//{*}action')
    def soap(action, args='', service='AVTransport', status=200):
        urn='urn:schemas-upnp-org:service:'+service+':1'
        body=f'<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><u:{action} xmlns:u="{urn}"><InstanceID>0</InstanceID>{args}</u:{action}></s:Body></s:Envelope>'
        return http_request('POST','/'+service,body.encode(),{'SOAPAction':f'"{urn}#{action}"'},status)
    assert 'audio/wav' in soap('GetProtocolInfo',service='ConnectionManager').findtext('.//Sink')
    soap('SetAVTransportURI','<CurrentURI>file:///bad</CurrentURI>',status=500)
    for bad in ('http://203.0.113.11/media','http://127.0.0.1@invalid/','http://169.254.169.254/file','https://example.org/path'):
        soap('SetAVTransportURI','<CurrentURI>'+bad+'</CurrentURI>',status=500)
    # The Linux sink drains immediately. A controlled gap lets us check both
    # starting and refilling, with an exact byte comparison across the gap.
    soap('SetAVTransportURI',f'<CurrentURI>http://127.0.0.1:{source.server_port}/jitter</CurrentURI>')
    soap('Play')
    def send(data):
        pieces.put(data)
        assert ack.get(timeout=3)
    def read_pcm(n):
        data = bytearray()
        while len(data)<n:
            assert select.select([proc.stdout],[],[],3)[0],len(data)
            chunk = os.read(proc.stdout.fileno(),n-len(data))
            assert chunk
            data.extend(chunk)
        return data
    def logged(message):
        while True:
            assert select.select([proc.stderr],[],[],3)[0] and proc.poll() is None,message
            if message in proc.stderr.readline(): break
    for i in range(2):
        # Default 350 ms at 44100 Hz requires 16 blocks of 1024 frames.
        part=pcm[i*8:i*8+4096]
        send(part*15)
        assert not select.select([proc.stdout],[],[],0.12)[0]
        send(part)
        assert read_pcm(65536)==part*16
        logged(b'buffering, underruns='+str(i+1).encode())
    send(pcm)
    pieces.put(b'')
    assert read_pcm(len(pcm))==pcm
    logged(b'DLNA summary underruns=2')
    print('DLNA prefill, two stalls, recovery and short tail OK')
    event='/events/RenderingControl'
    http_request('SUBSCRIBE',event,headers={'NT':'upnp:event','CALLBACK':'<http://127.0.0.2/>'},expected=412)
    sid=http_request('SUBSCRIBE',event,headers={'NT':'upnp:event','CALLBACK':f'<http://127.0.0.1:{source.server_port}/notify>'})['SID']
    def level_event(index, value):
        h,xml=notifications.get(timeout=4)
        assert h['SEQ']==str(index) and h['SID']==sid
        item=ET.fromstring(xml.findtext('.//LastChange'))
        assert item.find('.//{*}Volume').attrib['val']==str(value)
    level_event(0,100)
    http_request('SUBSCRIBE',event,headers={'SID':sid})
    for raw in [False,True]:
        url='http://127.0.0.1:%d/%sstream.raw?play=1&test=yes'%(source.server_port,'l16/' if raw else '')
        soap('SetAVTransportURI','<CurrentURI>'+escape(url)+'</CurrentURI><CurrentURIMetaData/>')
        if raw: soap('SetVolume','<DesiredVolume>50</DesiredVolume>','RenderingControl')
        soap('Play','<Speed>1</Speed>')
        out=b''
        while len(out)<len(pcm):
            assert select.select([proc.stdout],[],[],3)[0],len(out)
            more=os.read(proc.stdout.fileno(),len(pcm)-len(out))
            assert more
            out+=more
        assert out==(struct.pack('<4200h',*[int(x/2) for x in samples]) if raw else pcm)
        soap('Stop')
    level_event(1,50)
    http_request('UNSUBSCRIBE',event,headers={'SID':sid})
    with http.server.ThreadingHTTPServer(('127.0.0.2',0), Stream) as nas:
        threading.Thread(target=nas.serve_forever,daemon=True).start()
        base=f'http://127.0.0.2:{nas.server_port}/'
        meta='<DIDL-Lite><item>Test &amp; Track</item></DIDL-Lite>'
        def track(path):
            soap('SetAVTransportURI','<CurrentURI>'+base+path+'</CurrentURI><CurrentURIMetaData>'+escape(meta)+'</CurrentURIMetaData>')
            assert soap('GetMediaInfo').findtext('.//CurrentURIMetaData')==meta
        def drain():
            out=bytearray()
            deadline=time.time()+6
            while time.time()<deadline:
                while select.select([proc.stdout],[],[],0.01)[0]:
                    chunk=os.read(proc.stdout.fileno(),65536)
                    assert chunk
                    out.extend(chunk)
                if soap('GetTransportInfo').findtext('.//CurrentTransportState')=='STOPPED':
                    if not select.select([proc.stdout],[],[],0)[0]:return out
            raise AssertionError('playback timeout')
        for ext in ('mp3','flac','aac','m4a','wma','ogg'):
            track('tone.'+ext)
            soap('Play')
            out=drain()
            assert 28000<len(out)<70000 and any(out),(ext,len(out))
            print(ext,len(out))
        track('tone.flac')
        soap('SetNextAVTransportURI','<NextURI>'+base+'tone.mp3</NextURI>')
        soap('Play')
        assert len(drain())>80000
        track('long')
        soap('Play')
        assert select.select([proc.stdout],[],[],3)[0]
        soap('Pause')
        assert soap('GetTransportInfo').findtext('.//CurrentTransportState')=='PAUSED_PLAYBACK'
        soap('Seek','<Unit>REL_TIME</Unit><Target>00:00:03</Target>')
        assert soap('GetPositionInfo').findtext('.//RelTime')=='00:00:03'
        soap('Play')
        out=drain()
        assert ranged.is_set() and 340000<len(out)<500000,len(out)
        print('Events, NAS, metadata, next track, pause, seek, Range and resume OK')
    soap('SetMute','<DesiredMute>1</DesiredMute>','RenderingControl')
    assert soap('GetMute',service='RenderingControl').findtext('.//CurrentMute')=='1'
    soap('SetMute','<DesiredMute>0</DesiredMute>','RenderingControl')
    soap('SetAVTransportURI','<CurrentURI>http://127.0.0.1:%d/live</CurrentURI>'%source.server_port)
    soap('Play')
    assert select.select([proc.stdout],[],[],3)[0]
    proc.stdin.write(b'A');proc.stdin.flush()
    while True:
        assert select.select([proc.stderr],[],[],4)[0] and proc.poll() is None
        if b'AirPlay playing' in proc.stderr.readline(): break
    assert soap('GetTransportInfo').findtext('.//CurrentTransportState')=='STOPPED'
    soap('Play',status=500)
    print('SSDP, descriptions, SOAP, WAV, L16, gain, mute and AirPlay priority OK')

with tempfile.TemporaryDirectory() as tmp, http.server.ThreadingHTTPServer(('127.0.0.1',0), Stream) as source:
    threading.Thread(target=source.serve_forever,daemon=True).start()
    # Exercise the production dispatch with the real UPnP server. Substitute
    # only Shairport's macOS entry point so its invocation is observable.
    main=b'''#include "Renderer.c"
#include "Receiver.inc"
int snow_receiver_main(int argc, char **argv){
    fprintf(stderr,"Shairport entry\\n");
    while(getchar()!=EOF)snow_air(1);
    return 0;
}
#include "test-meter.inc"
int main(int argc,char **argv){return argc==2 ? test_meter() : run_receiver(argc,argv);}
'''
    subprocess.run(['cc','-Wno-deprecated-declarations','-Icodecs-linux','-Iffmpeg-8.1.4','-x','c','-','-x','none','-o',tmp+'/test',
        *['codecs-linux/lib'+x+'/lib'+x+'.a' for x in ('avformat','avcodec','swresample','avutil')],
        '-lcurl','-lexpat','-pthread','-lm'],input=main,check=True)
    subprocess.run([tmp+"/test","meter"],check=True,timeout=5)
    def worker(mode, tone=False):
        env=dict(os.environ,SNOW_UPNP_UUID='01234567-0123-4123-bcde-123456789abc',SNOW_UPNP_NAME=name)
        env.pop('SNOW_TEST',None)
        env.pop('SNOW_PROFILE',None)
        env.pop('SNOW_BUFFER',None)
        env.pop('SNOW_CHANNELS',None)
        if mode: env['SNOW_CHANNELS']=mode
        if tone: env['SNOW_TEST']='1'
        return subprocess.Popen([tmp+'/test'],stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE,bufsize=0,env=env)
    def first_line(proc):
        assert select.select([proc.stderr],[],[],4)[0]
        return proc.stderr.readline()
    def ssdp_free():
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as udp:
            udp.bind(('127.0.0.1',1900))
    for mode in ('both',None,'dlna','airplay','dlna'):
        proc=worker(mode)
        try:
            if mode!='airplay':
                msg=first_line(proc)
                assert b'UPnP ready' in msg,msg
                conn=http.client.HTTPConnection('127.0.0.1',int(msg.split()[-1]),timeout=3)
                conn.request('GET','/device.xml')
                assert ET.fromstring(conn.getresponse().read()).findtext('.//{*}friendlyName')==name
                conn.close()
            else:
                ssdp_free()
            if mode=='dlna':
                assert not select.select([proc.stderr],[],[],0.15)[0]
                proc.terminate()
                assert proc.wait(timeout=3)==0
            else:
                assert b'Shairport entry' in first_line(proc)
                proc.stdin.close()
                assert proc.wait(timeout=3)==0
        finally:
            if proc.poll() is None: proc.kill();proc.wait()
        ssdp_free()
    for mode,udp_port in [('scream',4010),('vban',6980)]:
        proc=worker(mode)
        try:
            assert b'ready UDP' in first_line(proc)
            with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sender:
                def push(data):
                    sender.sendto(data,('127.0.0.1',udp_port))
                push(b'junk')
                if mode=='scream':
                    push(bytes([1,24,2,3,0])+b'\xff\x01\x02\x00\x03\x04'*192)
                    expected=b'\x01\x02\x03\x04'*192
                else:
                    for seq in (0xffffffff,0,0,2):
                        push(struct.pack('<4s4B16sI',b'VBAN',16,127,1,1,b'Stream1',seq)+pcm[:512])
                    expected=pcm[:512]*2+bytes(512)+pcm[:512]
                assert select.select([proc.stdout],[],[],3)[0]
                data=bytearray()
                while len(data)<len(expected):
                    assert select.select([proc.stdout],[],[],2)[0]
                    chunk=os.read(proc.stdout.fileno(),4096)
                    assert chunk
                    data.extend(chunk)
                assert data==expected
                print(mode,'UDP PCM OK')
        finally:
            proc.terminate()
            proc.wait(timeout=3)
    # Reset a partially filled live queue without exiting or changing ports.
    env=dict(os.environ,SNOW_CHANNELS='vban',SNOW_RESET_PIPE='1',SNOW_BUFFER='30')
    proc=subprocess.Popen([tmp+'/test'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE,bufsize=0,env=env)
    try:
        assert b'ready UDP' in first_line(proc)
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sender:
            def send_live(i,value):
                data=struct.pack('<4s4B16sI',b'VBAN',3,239,1,1,b'Test',i)
                sender.sendto(data+bytes([value])*960,('127.0.0.1',6980))
            send_live(0,1)
            assert b'target=30 ms' in first_line(proc)
            proc.stdin.write(b'R')
            while b'stopped' not in first_line(proc): pass
            for i in range(8): send_live(i,2)
            assert select.select([proc.stdout],[],[],2)[0]
            data=os.read(proc.stdout.fileno(),384)
            assert data==bytes([2])*384
            print('Live reset and 2 ms output blocks OK')
    finally:
        proc.terminate()
        proc.wait(timeout=3)
    proc=worker('dlna',tone=True)
    proc.stdin.close()
    assert proc.wait(timeout=3)==0 and proc.stderr.read()==b'Shairport entry\n'
    print('Receiver modes, default, stop/rebind and local tone OK')
    proc=worker('both')
    try: check(proc,source)
    finally:
        proc.terminate();proc.wait()
        print(proc.stderr.read().decode())
