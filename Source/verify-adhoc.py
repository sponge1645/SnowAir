"""Check both SHA-256 CodeDirectories in the ad hoc cross-build. Not a trust check."""
import hashlib, plistlib, struct
from pathlib import Path

root = Path('SnowAir.app/Contents')
blob = (root / 'MacOS/SnowAir').read_bytes()
resources = (root / '_CodeSignature/CodeResources').read_bytes()
info = (root / 'Info.plist').read_bytes()
identifier = plistlib.loads(info)['CFBundleIdentifier']
assert plistlib.loads(resources)['files2']['Resources/SnowAir.icns']['hash2'] == hashlib.sha256((root/'Resources/SnowAir.icns').read_bytes()).digest()
assert struct.unpack_from('>II',blob) == (0xcafebabe,2)
cpus=set()
for index in range(2):
    cpu,_,start,length,_ = struct.unpack_from('>5I',blob,8+20*index)
    cpus.add(cpu)
    data=blob[start:start+length]
    pos=32
    for _ in range(struct.unpack_from('<I',data,16)[0]):
        op,size=struct.unpack_from('<II',data,pos)
        if op==0x1d: break
        pos+=size
    assert op==0x1d
    off=struct.unpack_from('<I',data,pos+8)[0]
    magic,_,count=struct.unpack_from('>III',data,off)
    assert magic==0xfade0cc0
    slots=dict(struct.unpack_from('>II',data,off+12+8*i) for i in range(count))
    cd=off+slots[0]
    magic,_,_,flags,hashes,name,special,n,limit=struct.unpack_from('>9I',data,cd)
    assert magic==0xfade0c02 and flags&2 and limit==off and special>=3
    assert data[cd+name:].split(b'\0',1)[0].decode()==identifier
    assert data[cd+36:cd+38]==bytes([32,2])
    page=1<<data[cd+39]
    assert n==(limit+page-1)//page
    def check(i,payload):
        p=cd+hashes+i*32
        assert data[p:p+32]==hashlib.sha256(payload).digest()
    for i in range(n):
        check(i,data[i*page:min(limit,(i+1)*page)])
    check(-1,info)
    check(-3,resources)
    print(hex(cpu),identifier,n,'pages and resources OK')
assert cpus=={0x1000007,0x100000c}
