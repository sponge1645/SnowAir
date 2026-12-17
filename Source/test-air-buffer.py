"""Run SnowAir's patched render callback on synthetic CoreAudio requests."""
import subprocess
import tempfile
import tarfile
from pathlib import Path

with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp)/'audio_coreaudio.c'
    with tarfile.open('s.tgz') as archive:
        source.write_bytes(archive.extractfile('shairport-sync-5.8.2/audio_coreaudio.c').read())
    for patch in ('audio.patch','dual.patch','air-buffer.patch'):
        subprocess.run(['patch',str(source)],stdin=open(patch,'rb'),check=True)
    code=source.read_text()
    callback=code[code.index('static pthread_mutex_t buffer_mutex'):code.index('static AudioDeviceID get_current_output_device')]
    test=r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
#include <string.h>
#include "Buffer.h"
typedef unsigned UInt32,AudioUnitRenderActionFlags;
typedef int OSStatus;
typedef struct { unsigned mFlags; uint64_t mHostTime; } AudioTimeStamp;
typedef struct { struct { uint8_t *mData; UInt32 mDataByteSize; } mBuffers[1]; } AudioBufferList;
enum { noErr=0, kAudioTimeStampHostTimeValid=1 };
static unsigned bytes_per_frame=8, frame_rate=44100;
static double gain=1;
''' + callback + r'''
int main(void) {
  assert(snow_preset(3)==1500);
  uint8_t ring[8192], out[8192];
  for(size_t i=0;i<sizeof ring;i++)ring[i]=i%251;
  audio_lmb=ring;
  audio_size=sizeof ring;
  AudioTimeStamp stamp={1,42};
  AudioBufferList io={{{out,sizeof out}}};
  reset_ring_buffer();
  // Startup silence must not count as a dropout.
  assert(!render_callback(NULL,NULL,&stamp,0,512,&io));
  assert(!snow_gap_count());
  snow_had_audio=1;
  audio_occupancy=sizeof ring;
  audio_toq=ring+6144;
  io.mBuffers[0].mDataByteSize=sizeof out;
  assert(!render_callback(NULL,NULL,&stamp,0,512,&io));
  assert(io.mBuffers[0].mDataByteSize==4096 && audio_occupancy==4096);
  assert(!memcmp(out,ring+6144,2048) && !memcmp(out+2048,ring,2048));
  assert(!render_callback(NULL,NULL,&stamp,0,512,&io));
  assert(!audio_occupancy && !snow_gap_count());
  for(int i=0;i<4;i++){
    assert(!render_callback(NULL,NULL,&stamp,0,512,&io));
    if(i<3)assert(!snow_take_starvation());
  }
  assert(snow_gap_count()==1 && snow_take_starvation() && !snow_take_starvation());
  for(int i=0;i<4096;i++)assert(!out[i]);
  reset_ring_buffer();
  assert(!snow_take_starvation());
  assert(render_callback(NULL,NULL,&stamp,0,1024,&io)!=0);
  return 0;
}
'''
    exe=Path(tmp)/'check'
    subprocess.run(['cc','-x','c','-','-pthread','-o',str(exe)],input=test.encode(),check=True)
    subprocess.run([str(exe)],check=True)
    print('AirPlay render frame count, wraparound, silence, underrun and recovery trigger OK')
