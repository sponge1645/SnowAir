// Isolate discovery from the real-time receive loop and ignore failures here.
static void *snow_vban_discovery(void *unused){
 int fd=socket(AF_INET,SOCK_DGRAM,0);
 if(fd<0)return NULL;
 int one=1;
 setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
#ifdef SO_REUSEPORT
 setsockopt(fd,SOL_SOCKET,SO_REUSEPORT,&one,sizeof one);
#endif
 struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_port=htons(46980);
 struct ifaddrs *list=NULL;
 if(snow_pin(fd,"SNOW_IF_VBAN")||bind(fd,(struct sockaddr*)&a,sizeof a)||getifaddrs(&list)){
  close(fd);return NULL;
 }
 for(struct ifaddrs *i=list;i;i=i->ifa_next){
  if(!i->ifa_addr||i->ifa_addr->sa_family!=AF_INET||!(i->ifa_flags&IFF_UP)||
     !(i->ifa_flags&IFF_MULTICAST)||(i->ifa_flags&(IFF_LOOPBACK|IFF_POINTOPOINT))||
     !snow_match("SNOW_IF_VBAN",i->ifa_name))continue;
  struct ip_mreq m;
  m.imr_multiaddr.s_addr=inet_addr("239.255.69.80");
  m.imr_interface=((struct sockaddr_in*)i->ifa_addr)->sin_addr;
  setsockopt(fd,IPPROTO_IP,IP_ADD_MEMBERSHIP,&m,sizeof m);
 }
 freeifaddrs(list);
 unsigned char reply[704]={0};
 memcpy(reply,"VBAN",4);reply[4]=96;reply[5]=128;
 memcpy(reply+8,"Ping",4);memcpy(reply+192,"SnowAir",7);
 gethostname((char*)reply+384,63);
 snprintf((char*)reply+192,64,"SnowAir %.53s",reply+384);
 time_t second=0;int sent=0;
 for(;;){
  unsigned char query[705];struct sockaddr_in from;socklen_t len=sizeof from;
  int n=recvfrom(fd,query,sizeof query,0,(struct sockaddr*)&from,&len);
  if(n<0){if(errno==EINTR)continue;break;}
  if(n!=704||memcmp(query,"VBAN\x60\0\0\0Ping",12))continue;
  time_t now=time(NULL);if(second!=now){second=now;sent=0;}
  struct in_addr local;
  if(sent++>=8||!lan("SNOW_IF_VBAN",from.sin_addr,&local))continue;
  sendto(fd,reply,sizeof reply,0,(struct sockaddr*)&from,len);
 }
 close(fd);return NULL;
}
