// Test the private IPC with full-scale left and half-scale right PCM.
#include <assert.h>
static int test_meter(void) {
  int fds[2];
  assert(pipe(fds)==0);
  assert(dup2(fds[1],1)==1);
  close(fds[1]);
  setenv("SNOW_METER","1",1);
  meter_start();
  for (int k=1;k<=4;k++) {
    int16_t signal[]={-32768,16384,32767,-16384};
    meter_receive(k,100,16,2,"127.0.0.1",2,1,0);
    if(k==1) meter_rtp(2,1,3);
    meter_audio(k,signal,2,16,48000,1,200,350,1);
    SnowMeter m;
    do {
      assert(read(fds[0],&m,sizeof m)==sizeof m);
    } while(m.kind!=k || !m.samples);
    assert(m.bytes==100 && m.packets==1 && m.missing==2 && m.late==1);
    assert(m.samples==2 && m.rails==2 && m.peak[0]==1 && m.peak[1]==0.5);
    assert(m.power[1]==0.5 && m.queue==200 && m.gaps==1 && m.target==350);
    if(k==1) assert(m.retry==3);
    assert(read(fds[0],&m,sizeof m)==sizeof m);
    assert(!m.samples && !m.peak[0] && m.rails==2);
  }
  return 0;
}
