// Private to Scream/VBAN. No decoder, device or disk calls in the socket thread.
typedef struct {
  struct sockaddr_in from;
  double stamp;
  int size;
  unsigned char bytes[4096];
} LivePacket;
#define LIVE_SLOTS 64
typedef struct {
  pthread_mutex_t lock;
  pthread_cond_t changed;
  int fd, head, count, failed;
  unsigned dropped;
  double cutoff;
  LivePacket ring[LIVE_SLOTS];
} LiveInbox;

static double wall_seconds(void) {
  struct timeval t;
  gettimeofday(&t,NULL);
  return t.tv_sec+t.tv_usec*1e-6;
}
static void *receive_live(void *arg) {
  LiveInbox *q=arg;
  snow_audio_priority("UDP socket");
  for (;;) {
    LivePacket pkt;
    struct iovec data={pkt.bytes,sizeof pkt.bytes};
    union { struct cmsghdr align; unsigned char bytes[128]; } control;
    struct msghdr msg={0};
    msg.msg_name=&pkt.from;
    msg.msg_namelen=sizeof pkt.from;
    msg.msg_iov=&data;
    msg.msg_iovlen=1;
    msg.msg_control=control.bytes;
    msg.msg_controllen=sizeof control.bytes;
    pkt.size=recvmsg(q->fd,&msg,0);
    if(pkt.size<0 && errno==EINTR) continue;
    pkt.stamp=wall_seconds();
    if(pkt.size>=0) {
      for(struct cmsghdr *c=CMSG_FIRSTHDR(&msg);c;c=CMSG_NXTHDR(&msg,c)) {
        if(c->cmsg_level==SOL_SOCKET && c->cmsg_type==SCM_TIMESTAMP &&
           c->cmsg_len>=CMSG_LEN(sizeof(struct timeval))) {
          struct timeval t;
          memcpy(&t,CMSG_DATA(c),sizeof t);
          pkt.stamp=t.tv_sec+t.tv_usec*1e-6;
        }
      }
    }
    pthread_mutex_lock(&q->lock);
    if(pkt.size<0) {
      q->failed=1;
      pthread_cond_signal(&q->changed);
      pthread_mutex_unlock(&q->lock);
      return NULL;
    }
    if(q->count==LIVE_SLOTS) {
      q->head=(q->head+1)%LIVE_SLOTS;
      q->count--;
      q->dropped++;
    }
    q->ring[(q->head+q->count++)%LIVE_SLOTS]=pkt;
    pthread_cond_signal(&q->changed);
    pthread_mutex_unlock(&q->lock);
  }
}

static int take_live(LiveInbox *q,LivePacket *pkt,int reset) {
  pthread_mutex_lock(&q->lock);
  if(reset) {q->head=q->count=0; q->cutoff=wall_seconds();}
  if(!q->count && !q->failed && !reset) {
    struct timeval t;
    gettimeofday(&t,NULL);
    long us=t.tv_usec+30000;
    struct timespec until={t.tv_sec+us/1000000,(us%1000000)*1000};
    pthread_cond_timedwait(&q->changed,&q->lock,&until);
  }
  double now=wall_seconds();
  double peak=0;
  int status=q->failed ? -1 : 0;
  while(q->count) {
    *pkt=q->ring[q->head];
    q->head=(q->head+1)%LIVE_SLOTS;
    q->count--;
    peak=fmax(peak,now-pkt->stamp);
    if(pkt->stamp>=q->cutoff && now-pkt->stamp<=0.060) {status=1;break;}
    q->dropped++;
  }
  int count=q->count;
  unsigned dropped=q->dropped;
  pthread_mutex_unlock(&q->lock);
  if(meter_fd>=0) {
    pthread_mutex_lock(&meter_lock);
    SnowMeter *m=&meters[meter_kind];
    m->udpDepth=count;
    m->udpAge=status==1 ? fmax(0,(now-pkt->stamp)*1000) : 0;
    m->udpDrops=dropped;
    if(1000*peak>m->udpPeak) m->udpPeak=1000*peak;
    if(reset) {m->resets++;m->aq=0;m->ppm=0;}
    pthread_mutex_unlock(&meter_lock);
  }
  return status;
}

// Smoothed FIFO feedback. Positive correction consumes input more quickly.
// Carry fractional phase across datagrams so clock matching never cuts a block.
static void live_clock(Playback *p) {
  // Measure total queued audio. A fixed four-block offset mistook normal
  // device buffering for drift, especially when the device slice changed.
  double ms=1000.0*p->block_frames/p->stream->rate;
  double queued=p->count*ms, ceiling=(p->threshold+2)*ms;
#ifdef __APPLE__
  Stream *s=p->stream;
  pthread_mutex_lock(&s->qlock);
  queued+=1000.0*s->hal->count/s->rate;
  ceiling=fmax(ceiling,1000.0*s->hal->limit/s->rate+ms);
  int running=s->hal->taken!=0;
  pthread_mutex_unlock(&s->qlock);
  if(!running) return;
#endif
  int window=p->stream->rate/p->block_frames;
  if(p->observations<2*window) {
    if(++p->observations>window) p->reference+=queued/window;
    if(p->observations==2*window)
      p->reference=fmax(ms*2,fmin(p->reference,ceiling));
    return;
  }
  p->error+=(queued-p->reference-p->error)*ms/1000;
  // Ignore sub-millisecond jitter, then adjust gradually in both directions.
  double drift=copysign(fmax(0,fabs(p->error)-1),p->error);
  double adjustment=fmax(-1000,fmin(1000,drift*50));
  p->ppm+=(adjustment-p->ppm)*ms/500;
}
