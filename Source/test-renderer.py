"""Exercise the real SSDP/HTTP/PCM path with local sockets and a memory sink."""
import http.client
import http.server
import os
import select
import socket
import struct
import subprocess
import tempfile
import threading
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape

name = 'Музыка & Mac · UPnP'
samples = list(range(-2100, 2100))  # multiple output buffers and an uneven tail
pcm = struct.pack('<4200h', *samples)
wave = struct.pack('<4sI4s4sIHHIIHH4sI', b'RIFF', 0xffffffff, b'WAVE', b'fmt ', 16,
                   1, 2, 44100, 176400, 4, 16, b'data', 0xffffffff - 36)

class Stream(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        raw = self.path.startswith('/l16/')
        data = struct.pack('>4200h', *samples) if raw else wave + pcm
        if self.path == '/live':
            self.send_response(200)
            self.end_headers()
            self.wfile.write(wave + pcm[:4096])
            self.connection.settimeout(5)
            self.connection.recv(1)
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
        return ET.fromstring(xml)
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
    main=b'#include "Renderer.c"\nint main(void){snow_upnp();while(getchar()!=EOF)snow_air(1);return 0;}'
    subprocess.run(['cc','-Wno-deprecated-declarations','-x','c','-','-o',tmp+'/test','-lcurl','-lexpat','-pthread'],input=main,check=True)
    proc=subprocess.Popen([tmp+'/test'],stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0,
        env=dict(os.environ,SNOW_UPNP_UUID='01234567-0123-4123-bcde-123456789abc',SNOW_UPNP_NAME=name))
    try: check(proc,source)
    finally:
        proc.terminate();proc.wait()
        print(proc.stderr.read().decode())
