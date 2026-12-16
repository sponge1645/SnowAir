"""Run on a clean macOS CI runner, using LaunchServices, local sockets only."""
import pathlib, re, socket, struct, subprocess, time

log = pathlib.Path.home() / 'Library/Logs/SnowAir.log'
start = time.time()
subprocess.run(['open', '-n', 'SnowAir.app'], check=True)
def wait_for(pattern):
    for attempt in range(100):
        if log.exists() and log.stat().st_mtime >= start - 1:
            contents = log.read_text(errors='replace')
            match = re.search(pattern, contents)
            if match:
                return match
        time.sleep(.15)
    raise RuntimeError('Missing log entry: '+pattern)

def stamp():
    return struct.pack('!Q', int((time.time()+2208988800)*2**32))

def exercise():
    port = int(wait_for(r'SnowAir RTSP port (\d+)').group(1))
    host = '127.0.0.1'
    udp = socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
    udp.bind((host,0))
    udp.settimeout(8)
    ctrl = socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
    ctrl.bind((host,0))
    sock = socket.create_connection((host,port),timeout=8)
    source = sock.makefile('rb')
    def send(seq,method,headers='',body=''):
        request = (f'{method} rtsp://{host}/123 RTSP/1.0\r\nCSeq: {seq}\r\n'
                   f'User-Agent: SnowAir-CI/1\r\n{headers}Content-Length: {len(body)}\r\n\r\n{body}')
        sock.sendall(request.encode())
        status = source.readline()
        print(method,status)
        assert b'200 OK' in status
        while True:
            line = source.readline()
            if line==b'\r\n': break
            assert line
    send(1,'ANNOUNCE','Content-Type: application/sdp\r\n',
         'v=0\r\no=iTunes 123 0 IN IP4 127.0.0.1\r\ns=iTunes\r\nc=IN IP4 127.0.0.1\r\nt=0 0\r\nm=audio 0 RTP/AVP 96\r\na=rtpmap:96 AppleLossless\r\na=fmtp:96 352 0 16 40 10 14 2 255 0 0 44100\r\n')
    send(2,'SETUP',f'Transport: RTP/AVP/UDP;unicast;mode=record;control_port={ctrl.getsockname()[1]};timing_port={udp.getsockname()[1]}\r\n')
    send(3,'RECORD','Session: 1\r\nRTP-Info: seq=1234;rtptime=456789\r\n')
    req, peer = udp.recvfrom(128)
    assert len(req)==32 and req[1]==0xd2
    udp.sendto(b'\x80\xd3'+req[2:4]+bytes(4)+req[24:]+stamp()+stamp(),peer)
    wait_for('UDP timing reply received')
    print('LaunchServices: local UDP timing exchange OK')
    send(4,'TEARDOWN','Session: 1\r\n')
try:
    exercise()
finally:
    if log.exists():
        for line in log.read_text(errors='replace').splitlines():
            if any(k in line for k in ['SnowAir:', 'error','warning','failed','fatal']):print(line)
