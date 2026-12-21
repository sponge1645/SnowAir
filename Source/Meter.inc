#include "Meter.h"
#include <sys/resource.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_time.h>
#endif
static SnowMeter meters[5];
static pthread_mutex_t meter_lock=PTHREAD_MUTEX_INITIALIZER;
static int meter_fd=-1;
static double meter_now(void) {
#ifdef __APPLE__
  static mach_timebase_info_data_t scale;
  if (!scale.denom) mach_timebase_info(&scale);
  return mach_absolute_time()*1e-9*scale.numer/scale.denom;
#else
  struct timeval t;
  gettimeofday(&t,NULL);
  return t.tv_sec+t.tv_usec*1e-6;
#endif
}
#include "Probe.inc"
void meter_receive(int kind,int bytes,int bits,int channels,const char *peer,
                   unsigned missed,unsigned late,unsigned bad) {
  if (meter_fd<0) return;
  pthread_mutex_lock(&meter_lock);
  SnowMeter *m=&meters[kind];
  m->kind=kind;
  m->bad+=bad;
  m->missing+=missed;
  m->late+=late;
  if (bytes>0) {
    double now=meter_now();
    if (m->rx && now-m->rx>m->gap) m->gap=now-m->rx;
    m->rx=now;
    m->bytes+=bytes;
    m->packets++;
    m->input=bits;
    m->channels=channels;
    if (peer) snprintf(m->peer,sizeof m->peer,"%s",peer);
  }
  pthread_mutex_unlock(&meter_lock);
}
void meter_rtp(uint64_t missing,uint64_t late,uint64_t retries) {
  if (meter_fd<0) return;
  pthread_mutex_lock(&meter_lock);
  meters[1].missing=missing;
  meters[1].late=late;
  meters[1].retry=retries;
  pthread_mutex_unlock(&meter_lock);
}
// Producer side only. Never run on the CoreAudio callback.
void meter_audio(int kind,const void *data,int frames,int bits,int rate,
                 double gain,int queued,int target,unsigned gaps) {
  if (meter_fd<0 || !data || frames<=0) return;
  meter_probe(kind,1,data,frames,bits/8,2,0,gain);
  double peak[2]={0},power[2]={0};
  unsigned rails=0;
  for (int i=0;i<frames*2;i++) {
    int c=i&1;
    int32_t v=bits==16 ? ((const int16_t*)data)[i] : ((const int32_t*)data)[i];
    double full=bits==16 ? 32768.0 : 2147483648.0;
    double amp=(v<0 ? -(double)v : (double)v)*gain;
    if (amp>=full-(v>=0)) rails++;
    amp/=full;
    if (amp>peak[c]) peak[c]=amp;
    power[c]+=amp*amp;
  }
  pthread_mutex_lock(&meter_lock);
  SnowMeter *m=&meters[kind];
  m->kind=kind;
  m->pcm=meter_now();
  m->rate=rate;
  m->bits=bits;
  m->queue=queued;
  m->target=target;
  m->gaps=gaps;
  m->rails+=rails;
  m->samples+=frames;
  for(int c=0;c<2;c++) {
    if(peak[c]>m->peak[c]) m->peak[c]=peak[c];
    m->power[c]+=power[c];
  }
  pthread_mutex_unlock(&meter_lock);
}
static double meter_system(void) {
#ifdef __APPLE__
  static host_cpu_load_info_data_t old;
  host_cpu_load_info_data_t h;
  mach_msg_type_number_t n=HOST_CPU_LOAD_INFO_COUNT;
  host_t host=mach_host_self();
  int err=host_statistics(host,HOST_CPU_LOAD_INFO,(host_info_t)&h,&n);
  mach_port_deallocate(mach_task_self(),host);
  if (!err) {
    double sum=0,idle=h.cpu_ticks[CPU_STATE_IDLE]-old.cpu_ticks[CPU_STATE_IDLE];
    for(int i=0;i<CPU_STATE_MAX;i++) sum+=h.cpu_ticks[i]-old.cpu_ticks[i];
    old=h;
    if(sum) return 100*(1-idle/sum);
  }
#endif
  return -1;
}
static void *meter_report(void *unused) {
  double last=0,prev=0;
  meter_system();
  for (;;) {
    usleep(100000);
    struct rusage usage={0};
    getrusage(RUSAGE_SELF,&usage);
    double cpu=usage.ru_utime.tv_sec+usage.ru_stime.tv_sec+
      (usage.ru_utime.tv_usec+usage.ru_stime.tv_usec)*1e-6;
    double system=meter_system();
    pthread_mutex_lock(&meter_lock);
    double now=meter_now();
    int k=0;
    for(int i=1;i<=4;i++)
      if(meters[i].kind && (!k || fmax(meters[i].pcm,meters[i].rx)>
                                    fmax(meters[k].pcm,meters[k].rx))) k=i;
    SnowMeter snapshot[5];
    memcpy(snapshot,meters,sizeof snapshot);
    for(int i=1;i<=4;i++) {
      meters[i].samples=0;
      meters[i].gap=0;
      for(int c=0;c<2;c++) meters[i].peak[c]=meters[i].power[c]=0;
    }
    pthread_mutex_unlock(&meter_lock);
    for(int i=1;i<=4;i++) if(snapshot[i].kind){
      snapshot[i].time=now;
      probe_report(&snapshot[i]);
    }
    SnowMeter m=snapshot[k];
    m.time=now;
    m.system=system;
    m.cpu=last && now>last ? 100*(cpu-prev)/(now-last) : 0;
    last=now;
    prev=cpu;
    if(write(meter_fd,&m,sizeof m)<0 && errno==EPIPE) break;
  }
  return NULL;
}
// A private nonblocking pipe, with records smaller than PIPE_BUF.
void meter_start(void) {
  if (!getenv("SNOW_METER")) return;
  int fd=dup(1);
  if(fd<0) return;
  dup2(2,1);
  if(fcntl(fd,F_SETFL,O_NONBLOCK)<0) {close(fd);return;}
  meter_fd=fd;
  pthread_t thread;
  if(!pthread_create(&thread,NULL,meter_report,NULL)) pthread_detach(thread);
}

// Passive observations only. Never called from the audio callback.
static void meter_wait(int kind,double ms) {
  pthread_mutex_lock(&meter_lock);
  SnowMeter *m=&meters[kind];
  m->waits++;
  if(ms>m->waitPeak) m->waitPeak=ms;
  pthread_mutex_unlock(&meter_lock);
}
static void meter_udp(int kind,double ms,unsigned concealed) {
  pthread_mutex_lock(&meter_lock);
  SnowMeter *m=&meters[kind];
  m->stamped=ms>=0;
  m->udpAge=ms;
  if(ms>m->udpPeak) m->udpPeak=ms;
  m->concealed+=concealed;
  pthread_mutex_unlock(&meter_lock);
}
static void meter_fill(int kind,int rate,int bytes,int capacityMs,unsigned gaps) {
  if (meter_fd<0) return;
  pthread_mutex_lock(&meter_lock);
  SnowMeter *m=&meters[kind];
  m->rate=rate;
  m->bits=16;
  m->queue=bytes*250LL/rate;
  m->target=capacityMs;
  m->gaps=gaps;
  pthread_mutex_unlock(&meter_lock);
}
