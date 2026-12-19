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
    if (!i->ifa_addr || i->ifa_addr->sa_family!=AF_INET ||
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
  Playback *fifo=s->fifo;
  const unsigned char *p=d->data+d->width-2;
  for (int i=0;i<d->count;i++) {
    int pair[2];
    for(int c=0;c<2;c++) {
      int j=(i*d->channels+(d->channels==2 ? c : 0))*d->width;
      pair[c]=silence ? 0 : (int16_t)(p[j]|(p[j+1]<<8));
    }
    if(!fifo->primed) {
      memcpy(fifo->previous,pair,sizeof pair);
      fifo->phase=1;
      fifo->primed=1;
    }
    while(fifo->phase<=1) {
      for(int c=0;c<2;c++) {
        int16_t value=fifo->previous[c]+(pair[c]-fifo->previous[c])*fifo->phase;
        memcpy(s->pcm+s->used,&value,2);
        s->used+=2;
      }
      fifo->phase+=1+fifo->ppm*1e-6;
      if(s->used==fifo->block_frames*4 && !submit(s)) return 0;
    }
    fifo->phase-=1;
    memcpy(fifo->previous,pair,sizeof pair);
  }
  return 1;
}

int snow_udp(int vban) {
  meter_kind=vban ? SnowVBAN : SnowScream;
  pcm_source=vban ? "VBAN" : "Scream";
  int fd=socket(AF_INET,SOCK_DGRAM,0);
  if (fd<0) return 1;
  int stamp=1;
  setsockopt(fd,SOL_SOCKET,SO_TIMESTAMP,&stamp,sizeof stamp);
  int size=64*1024;
  setsockopt(fd,SOL_SOCKET,SO_RCVBUF,&size,sizeof size);
  struct sockaddr_in addr={0};
  addr.sin_family=AF_INET;
  addr.sin_port=htons(vban ? 6980 : 4010);
  if (bind(fd,(struct sockaddr *)&addr,sizeof addr)) {
    perror("SnowAir UDP bind");
    close(fd);
    return 1;
  }
  if (!vban && !join_scream(fd))
    fprintf(stderr,"SnowAir: Scream multicast unavailable, unicast only\n");
  fprintf(stderr,"SnowAir: %s ready UDP %d\n",vban?"VBAN":"Scream",ntohs(addr.sin_port));
  snow_audio_priority("UDP input");
  Stream s={0};
  Datagram active={0};
  struct sockaddr_in peer={0};
  static LiveInbox inbox;
  inbox.fd=fd;
  pthread_mutex_init(&inbox.lock,NULL);
  pthread_cond_init(&inbox.changed,NULL);
  pthread_t reader;
  if(pthread_create(&reader,NULL,receive_live,&inbox)) return 1;
  pthread_detach(reader);
  int control=getenv("SNOW_RESET_PIPE") && !fcntl(0,F_SETFL,O_NONBLOCK);
  double last=0;
  for (;;) {
    char request[64];
    int reset=control && read(0,request,sizeof request)>0;
    LivePacket pkt;
    int ready=take_live(&inbox,&pkt,reset);
    if(ready<0) return 1;
    double now=wall_seconds();
    if(s.fifo && (reset || now-last>.3)) {
      if(reset) {
        pthread_mutex_lock(&lock);
        playing=0;
        pthread_mutex_unlock(&lock);
      } else submit(&s);
      finish_output(&s);
      memset(&s,0,sizeof s);
      fprintf(stderr,"SnowAir: %s stopped\n",pcm_source);
    }
    if(!ready) continue;
    struct sockaddr_in from=pkt.from;
    int n=pkt.size;
    unsigned char *packet=pkt.bytes;
    Datagram d={0};
    if (!parse_audio(&d,packet,n,vban)) {
      meter_receive(meter_kind,0,0,0,NULL,0,0,1); continue;
    }
    unsigned missed=0;
    if (!s.fifo) {
      struct in_addr local;
      if (!lan(from.sin_addr,&local)) continue;
      peer=from;
      active=d;
      s.rate=d.rate;
      s.live=1;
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
        if (delta<=5)
          for (unsigned i=1;i<delta;i++)
            if (!push_datagram(&s,&d,1)) return 1;
        active.seq=d.seq;
      }
    }
    last=wall_seconds();
    char ip[INET_ADDRSTRLEN];
    meter_receive(meter_kind,n,d.width*8,d.channels,
                  inet_ntop(AF_INET,&from.sin_addr,ip,sizeof ip),missed,0,0);
    if (!push_datagram(&s,&d,0)) return 1;
  }
}
