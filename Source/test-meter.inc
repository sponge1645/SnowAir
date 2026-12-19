// Test the private IPC with full-scale left and half-scale right PCM.
#include <assert.h>
static int test_meter(void) {
  // 2 ms packets, device pulls of unrelated sizes, and a ring wrap.
  static LiveOutput out;
  out.head=LIVE_FRAMES-40;
  unsigned char input[96*4*8], rendered[1024*4];
  for(unsigned i=0;i<sizeof input;i++) input[i]=(unsigned char)(i%251);
  for(int i=0;i<8;i++) append_live(&out,input+i*384,96);
  assert(pull_live(&out,rendered,512)==512);
  assert(!memcmp(rendered,input,2048));
  assert(pull_live(&out,rendered,1024)==256);
  assert(!memcmp(rendered,input+2048,1024));
  for(int i=1024;i<4096;i++) assert(!rendered[i]);
  assert(out.taken==768 && out.shortages==1 && out.count==0);
  append_live(&out,input,96);
  assert(pull_live(&out,rendered,96)==96 && !out.dry);
  Stream s={0};
  Playback p={0};
  s.live=1; s.rate=48000; s.fifo=&p;
  p.stream=&s; p.threshold=15; p.block_frames=96; p.capacity=21;
  p.blocks=calloc(p.capacity,sizeof(PcmBlock));
  pthread_mutex_init(&p.mutex,NULL);
  pthread_cond_init(&p.changed,NULL);
  playing=1;
  meter_kind=SnowVBAN;
  for(int i=0;i<2000;i++){
    s.used=384;
    memset(s.pcm,i,384);
    assert(submit(&s));
  }
  assert(p.count==21 && p.queued_bytes==21*384 && meters[SnowVBAN].pcmDrops==1979);
  assert(p.blocks[p.head].data[0]==(unsigned char)1979);
  assert(p.ppm>0 && p.ppm<=1000);
  // A stable level at the startup threshold must not force a correction.
  p.observations=0;
  p.ppm=p.error=p.reference=0;
  p.count=p.threshold;
  for(int i=0;i<4000;i++) live_clock(&p);
  assert(fabs(p.ppm)<0.01);
  p.count=1;
  for(int i=0;i<4000;i++) live_clock(&p);
  assert(p.ppm<0 && p.ppm>=-1000);
  free(p.blocks);
  pthread_mutex_destroy(&p.mutex);
  pthread_cond_destroy(&p.changed);
  static LiveInbox inbox;
  pthread_mutex_init(&inbox.lock,NULL);
  inbox.count=2;
  inbox.ring[0].stamp=wall_seconds()-1.5;
  inbox.ring[1].stamp=wall_seconds();
  LivePacket pkt;
  assert(take_live(&inbox,&pkt,0)==1 && inbox.dropped==1);
  pthread_mutex_destroy(&inbox.lock);
  memset(meters,0,sizeof meters);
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
