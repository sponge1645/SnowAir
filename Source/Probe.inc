// One producer per protocol and tap. Keep only two preceding samples per
// channel for transient detection, never record audio. No device callback I/O.
#include <time.h>
typedef struct {
  double prev[2], older[2], time;
  int run[2], seen, format;
} Probe;
static Probe probes[5][2];

void meter_probe(int kind,int out,const void *pcm,int frames,int width,
                 int channels,int bigEndian,double gain) {
  if(meter_fd<0 || !pcm || frames<=0 || channels<1 || channels>2 ||
     width<2 || width>4 || kind<1 || kind>4 || out<0 || out>1) return;
  const unsigned char *data=pcm;
  double now=meter_now();
  int format=width*10+channels;
  Probe *p=&probes[kind][out];
  if(now-p->time>.25 || format!=p->format) memset(p,0,sizeof *p);
  p->time=now;
  p->format=format;
  unsigned clips=0,spikes=0;
  for(int i=0;i<frames;i++){
    for(int c=0;c<channels;c++,data+=width){
      uint32_t raw=0;
      for(int j=0;j<width;j++) raw|=(uint32_t)data[bigEndian?width-1-j:j]<<(8*j);
      double x=(int32_t)(raw<<(8*(4-width)))*(gain/2147483648.0);
      // One event for each run of >=3 near-full-scale samples.
      if(fabs(x)>=.9999){
        if(p->run[c]<3 && ++p->run[c]==3) clips++;
      } else p->run[c]=0;
      // Isolated impulse with a quick return to the local baseline.
      if(p->seen==2 && fabs(x-p->older[c])<.04 &&
         fabs(p->prev[c]-(x+p->older[c])*.5)>.30) spikes++;
      p->older[c]=p->prev[c];
      p->prev[c]=x;
    }
    if(p->seen<2) p->seen++;
  }
  if(clips || spikes){
    pthread_mutex_lock(&meter_lock);
    meters[kind].clips[out]+=clips;
    meters[kind].spikes[out]+=spikes;
    pthread_mutex_unlock(&meter_lock);
  }
}

// Only the 10 Hz reporting thread writes to the log. Keep per-channel
// history so AirPlay/DLNA switching cannot transfer warnings between them.
static void probe_report(SnowMeter *m) {
  static SnowMeter prev[5];
  static double logged[5],until[5];
  static unsigned flags[5],pending[5];
  static const char *names[]={"","AirPlay","DLNA","Scream","VBAN"};
  int k=m->kind;
  if(!k) return;
  SnowMeter *old=&prev[k];
  unsigned event=0;
  for(int j=0;j<2;j++)
    if(m->clips[j]>old->clips[j] || m->spikes[j]>old->spikes[j]) event|=1u<<j;
  if(m->missing>old->missing || m->late>old->late || m->concealed>old->concealed ||
     m->stalePackets>old->stalePackets || m->trimmedBlocks>old->trimmedBlocks) event|=4;
  if(m->gaps>old->gaps || m->outputErrors>old->outputErrors) event|=8;
  if(event){
    flags[k]=event;
    until[k]=m->time+5;
    pending[k]|=event;
  }
  m->warning=m->time<until[k]?flags[k]:0;
  *old=*m;
  if(!pending[k] || m->time-logged[k]<1) return;
  time_t now=time(NULL);
  struct tm local;
  localtime_r(&now,&local);
  fprintf(stderr,"%02d:%02d:%02d SnowAir diagnostic %s possible artifact [%s%s%s%s] totals input/output limit=%llu/%llu impulse=%llu/%llu missing=%llu late=%llu stale=%llu trim=%llu gaps=%llu errors=%llu\n",
    local.tm_hour,local.tm_min,local.tm_sec,names[k],
    pending[k]&1?" input":"",pending[k]&2?" pre-CoreAudio":"",
    pending[k]&4?" packets/FIFO":"",pending[k]&8?" output":"",
    (unsigned long long)m->clips[0],(unsigned long long)m->clips[1],
    (unsigned long long)m->spikes[0],(unsigned long long)m->spikes[1],
    (unsigned long long)m->missing,(unsigned long long)m->late,
    (unsigned long long)m->stalePackets,(unsigned long long)m->trimmedBlocks,
    (unsigned long long)m->gaps,(unsigned long long)m->outputErrors);
  logged[k]=m->time;
  pending[k]=0;
}
