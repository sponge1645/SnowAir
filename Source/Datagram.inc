// Exclusive Windows receivers. Feed stereo signed LE16 to the same bounded
// queue and selected AudioQueue device as the HTTP renderer.
typedef struct {
  int rate, width, channels, count;
  uint32_t seq;
  unsigned char name[16];
  const unsigned char *data;
} Datagram;

static int parse_audio(Datagram *d, const unsigned char *b, int n, int vban) {
  if (vban) {
    static const int rates[] = {0,0,0,48000,96000,192000,0,0,0,32000,
                                 0,0,0,0,0,0,44100,88200,176400};
    if (n < 28 || memcmp(b,"VBAN",4) || b[4] >= sizeof rates/sizeof *rates ||
        !rates[b[4]] || b[6]>1 || b[7]<1 || b[7]>3)
      return 0;
    d->rate=rates[b[4]];
    d->channels=b[6]+1;
    d->width=b[7]+1;
    d->count=b[5]+1;
    memcpy(d->name,b+8,16);
    d->seq=le32(b+24);
    d->data=b+28;
    return n==28+d->count*d->width*d->channels;
  }
  if (n!=1157 || (b[1]!=16 && b[1]!=24 && b[1]!=32) ||
      (b[2]!=1 && b[2]!=2)) return 0;
  int mult=b[0]&127;
  if (mult!=1 && mult!=2 && mult!=4) return 0;
  d->rate=(b[0]&128 ? 44100 : 48000)*mult;
  d->width=b[1]/8;
  d->channels=b[2];
  d->count=1152/(d->channels*d->width);
  d->data=b+5;
  return 1;
}

static int join_scream(int fd) {
  struct ifaddrs *list;
  if (getifaddrs(&list)) return 0;
  int joined=0;
  for (struct ifaddrs *i=list;i;i=i->ifa_next) {
    if (!snow_match("SNOW_IF_SCREAM",i->ifa_name) || !i->ifa_addr || i->ifa_addr->sa_family!=AF_INET ||
        !(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_MULTICAST)) continue;
    struct ip_mreq m;
    m.imr_multiaddr.s_addr=inet_addr("239.255.77.77");
    m.imr_interface=((struct sockaddr_in *)i->ifa_addr)->sin_addr;
    if (!setsockopt(fd,IPPROTO_IP,IP_ADD_MEMBERSHIP,&m,sizeof m)) joined++;
  }
  freeifaddrs(list);
  return joined;
}

static int push_datagram(Stream *s, Datagram *d, int silence) {
  size_t limit=s->fastUDP ? ((Playback *)s->fifo)->blockFrames*4 : sizeof s->pcm;
  const unsigned char *p=d->data+d->width-2;
  for (int i=0;i<d->count;i++) {
    for (int c=0;c<2;c++) {
      int j=(i*d->channels+(d->channels==2 ? c : 0))*d->width;
      s->pcm[s->used++]=silence ? 0 : p[j];
      s->pcm[s->used++]=silence ? 0 : p[j+1];
    }
    if (s->used==limit && !submit(s)) return 0;
  }
  return 1;
}

// Read the same single datagram, with the kernel arrival time if supported.
// The ordinary mode uses timestamps solely for diagnostics.
static int timed_read(int fd,unsigned char *packet,size_t size,
                      struct sockaddr_in *from,double *age) {
  struct iovec data={packet,size};
  union { struct cmsghdr align; unsigned char bytes[128]; } control;
  struct msghdr msg={0};
  msg.msg_name=from;
  msg.msg_namelen=sizeof *from;
  msg.msg_iov=&data;
  msg.msg_iovlen=1;
  msg.msg_control=control.bytes;
  msg.msg_controllen=sizeof control.bytes;
  int n=recvmsg(fd,&msg,0);
  if(n<0) return n;
  struct timeval now;
  gettimeofday(&now,NULL);
  for(struct cmsghdr *c=CMSG_FIRSTHDR(&msg);c;c=CMSG_NXTHDR(&msg,c)){
    if(c->cmsg_level==SOL_SOCKET && c->cmsg_type==SCM_TIMESTAMP &&
       c->cmsg_len>=CMSG_LEN(sizeof(struct timeval))){
      struct timeval t;
      memcpy(&t,CMSG_DATA(c),sizeof t);
      *age=(now.tv_sec-t.tv_sec)*1000.0+(now.tv_usec-t.tv_usec)/1000.0;
      break;
    }
  }
  return n;
}

#include "VbanDiscovery.inc"
int snow_udp(int vban) {
  meter_kind=vban ? SnowVBAN : SnowScream;
  pcm_source=vban ? "VBAN" : "Scream";
  int fd=socket(AF_INET,SOCK_DGRAM,0);
  if (fd<0) return 1;
  int enabled=1;
  int fast=getenv("SNOW_FAST_UDP") && !strcmp(getenv("SNOW_FAST_UDP"),"1");
  int timed=(fast || meter_fd>=0) && !setsockopt(fd,SOL_SOCKET,SO_TIMESTAMP,&enabled,sizeof enabled);
  int size=512*1024;
  setsockopt(fd,SOL_SOCKET,SO_RCVBUF,&size,sizeof size);
  struct sockaddr_in addr={0};
  addr.sin_family=AF_INET;
  addr.sin_port=htons(vban ? 6980 : 4010);
  const char *key=vban ? "SNOW_IF_VBAN" : "SNOW_IF_SCREAM";
  struct in_addr chosen={0};
  if (snow_address(key,vban ? &addr.sin_addr : &chosen) || snow_pin(fd,key) ||
      bind(fd,(struct sockaddr *)&addr,sizeof addr)) {
    perror("SnowAir UDP bind");
    close(fd);
    return 1;
  }
  if (!vban && !join_scream(fd))
    fprintf(stderr,"SnowAir: Scream multicast unavailable, unicast only\n");
  fprintf(stderr,"SnowAir: %s ready UDP %d\n",vban?"VBAN":"Scream",ntohs(addr.sin_port));
  if(vban){pthread_t t;if(!pthread_create(&t,NULL,snow_vban_discovery,NULL))pthread_detach(t);}
  snow_audio_priority("UDP input");
  Stream s={0};
  Datagram active={0};
  struct sockaddr_in peer={0};
  unsigned char packet[4096];
  struct timeval last={0};
  for (;;) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd,&set);
    struct timeval timeout={0,100000};
    int ready=select(fd+1,&set,NULL,NULL,&timeout);
    if (ready<0 && errno==EINTR) continue;
    if (ready<0) return 1;
    struct timeval now;
    gettimeofday(&now,NULL);
    if (s.fifo && ((now.tv_sec-last.tv_sec)*1000000LL+now.tv_usec-last.tv_usec)>300000) {
      submit(&s);
      finish_output(&s);
      memset(&s,0,sizeof s);
      fprintf(stderr,"SnowAir: %s stopped\n",pcm_source);
    }
    if (!ready) continue;
    struct sockaddr_in from;
    socklen_t len=sizeof from;
    double age=-1;
    int n=timed ? timed_read(fd,packet,sizeof packet,&from,&age) :
          recvfrom(fd,packet,sizeof packet,0,(struct sockaddr *)&from,&len);
    Datagram d={0};
    if (!parse_audio(&d,packet,n,vban)) {
      meter_receive(meter_kind,0,0,0,NULL,0,0,1); continue;
    }
    unsigned missed=0;
    int stale=fast && age>40;
    if(stale && !s.fifo){
      if(meter_fd>=0){
        pthread_mutex_lock(&meter_lock);
        meters[meter_kind].stalePackets++;
        pthread_mutex_unlock(&meter_lock);
      }
      continue;
    }
    if (!s.fifo) {
      struct in_addr local;
      if (!lan(key,from.sin_addr,&local)) continue;
      peer=from;
      active=d;
      s.fastUDP=fast;
      s.rate=d.rate;
      playing=1;
      s.ticket=generation;
#ifdef __APPLE__
      pthread_mutex_init(&s.qlock,NULL);
#endif
      if (!open_output(&s)) {
        close_output(&s);
        fprintf(stderr,"SnowAir: UDP audio output failed\n");
        return 1;
      }
      fprintf(stderr,"SnowAir: %s %d Hz %d bit %d ch\n",vban?"VBAN":"Scream",
              d.rate,8*d.width,d.channels);
    } else {
      if (from.sin_addr.s_addr!=peer.sin_addr.s_addr || from.sin_port!=peer.sin_port ||
          memcmp(active.name,d.name,16) || active.rate!=d.rate ||
          active.width!=d.width || active.channels!=d.channels) continue;
      if (vban) {
        uint32_t delta=d.seq-active.seq;
        if (!delta || delta>=0x80000000u) {
          meter_receive(meter_kind,0,0,0,NULL,0,1,0); continue;
        }
        missed=delta-1;
        // Bound concealment even for discontinuous counters.
        if (!stale && delta<=5)
          for (unsigned i=1;i<delta;i++)
            if (!push_datagram(&s,&d,1)) return 1;
        active.seq=d.seq;
      }
    }
    meter_probe(meter_kind,0,d.data,d.count,d.width,d.channels,0,1);
    if(meter_fd>=0) meter_udp(meter_kind,age,!stale && missed<=4 ? missed : 0);
    last=now;
    char ip[INET_ADDRSTRLEN];
    meter_receive(meter_kind,n,d.width*8,d.channels,
                  inet_ntop(AF_INET,&from.sin_addr,ip,sizeof ip),missed,0,0);
    // Advance the sequence even when skipping old packets so concealment
    // cannot put the skipped time back into the stream.
    if(stale){
      s.used=0;
      if(meter_fd>=0){
        pthread_mutex_lock(&meter_lock);
        meters[meter_kind].stalePackets++;
        pthread_mutex_unlock(&meter_lock);
      }
      continue;
    }
    if (!push_datagram(&s,&d,0)) return 1;
  }
}
