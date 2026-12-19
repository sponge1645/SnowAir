// Test the private IPC with full-scale left and half-scale right PCM.
#include <assert.h>
static int test_meter(void) {
  // Same payload and order with ancillary timestamps enabled.
  int fd=socket(AF_INET,SOCK_DGRAM,0), enable=1;
  struct sockaddr_in addr={0},from={0};
  addr.sin_family=AF_INET;
  addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  socklen_t len=sizeof addr;
  assert(fd>=0 && !bind(fd,(struct sockaddr *)&addr,len));
  assert(!getsockname(fd,(struct sockaddr *)&addr,&len));
  assert(!setsockopt(fd,SOL_SOCKET,SO_TIMESTAMP,&enable,sizeof enable));
  unsigned char packet[1468]={0}, copy[4096];
  for(int i=0;i<8;i++){
    packet[0]=i;
    assert(sendto(fd,packet,sizeof packet,0,(struct sockaddr *)&addr,len)==sizeof packet);
  }
  usleep(5000);
  for(int i=0;i<8;i++){
    double age=-1;
    packet[0]=i;
    assert(timed_read(fd,copy,sizeof copy,&from,&age)==sizeof packet);
    assert(age>=0 && !memcmp(packet,copy,sizeof packet) && from.sin_port==addr.sin_port);
  }
  close(fd);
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
    meter_wait(k,8);
    meter_wait(k,4);
    meter_udp(k,13,2);
    meter_udp(k,1,0);
    meter_audio(k,signal,2,16,48000,1,200,350,1);
    SnowMeter m;
    do {
      assert(read(fds[0],&m,sizeof m)==sizeof m);
    } while(m.kind!=k || !m.samples);
    assert(sizeof m<=512 && m.stamped && m.udpAge==1 && m.udpPeak==13);
    assert(m.waits==2 && m.waitPeak==8 && m.concealed==2);
    assert(m.bytes==100 && m.packets==1 && m.missing==2 && m.late==1);
    assert(m.samples==2 && m.rails==2 && m.peak[0]==1 && m.peak[1]==0.5);
    assert(m.power[1]==0.5 && m.queue==200 && m.gaps==1 && m.target==350);
    if(k==1) assert(m.retry==3);
    assert(read(fds[0],&m,sizeof m)==sizeof m);
    assert(!m.samples && !m.peak[0] && m.rails==2);
  }
  return 0;
}
