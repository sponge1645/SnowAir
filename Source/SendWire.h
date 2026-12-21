#pragma once
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <strings.h>
#include <errno.h>

typedef struct {
 int rt,media,timing,control,cseq,code;
 struct sockaddr_in target;
 char local[32],url[100],session[100];
 uint32_t stamp,ssrc,seq;
 int first;
} SATx;
static int sa_socket(int type){
 int fd=socket(AF_INET,type,0);
 if(fd<0)return -1;
 int one=1;
#ifdef SO_NOSIGPIPE
 setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof one);
#else
 (void)one;
#endif
 struct timeval tv={2,0};
 setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);
 setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
 return fd;
}
static int sa_connect(int fd,struct sockaddr_in addr,int port){
 if(fd<0)return 0;
 addr.sin_port=htons(port);
 int flags=fcntl(fd,F_GETFL);
 fcntl(fd,F_SETFL,flags|O_NONBLOCK);
 int ok=connect(fd,(struct sockaddr*)&addr,sizeof addr)==0;
 if(!ok && errno==EINPROGRESS){
  struct pollfd p={fd,POLLOUT,0};int err=1;socklen_t n=sizeof err;
  ok=poll(&p,1,2200)>0 && !getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&n) && !err;
 }
 fcntl(fd,F_SETFL,flags);return ok;
}
static int sa_bind(int fd,const char *ip){
 struct sockaddr_in a={0};a.sin_family=AF_INET;inet_pton(AF_INET,ip,&a.sin_addr);
 socklen_t n=sizeof a;
 if(fd<0 || bind(fd,(struct sockaddr*)&a,n)||getsockname(fd,(struct sockaddr*)&a,&n))return 0;
 return ntohs(a.sin_port);
}
static int sa_write(int fd,const void *buf,int len){
 while(len>0){
  int n=send(fd,buf,len,0);
  if(n<=0)return 0;
  len-=n;buf=(const char*)buf+n;
 }return 1;
}
static int sa_read(int fd,char *buf,int size){
 int off=0;buf[0]=0;
 while(off<size-1){
  struct pollfd p={fd,POLLIN,0};if(poll(&p,1,2000)<=0)return 0;
  int n=recv(fd,buf+off,size-1-off,0);if(n<=0)return 0;
  off+=n;buf[off]=0;if(strstr(buf,"\r\n\r\n"))return 1;
 }return 0;
}
static void sa32(unsigned char *b,uint32_t v){v=htonl(v);memcpy(b,&v,4);}
static void sa_ntp(unsigned char *b){
 struct timeval t;gettimeofday(&t,NULL);sa32(b,(uint32_t)t.tv_sec+2208988800U);
 sa32(b+4,((uint64_t)t.tv_usec<<32)/1000000);
}
static int sa_request(SATx *s,const char *method,const char *extra,const char *body,char *reply){
 char buf[4096];
 int n=snprintf(buf,sizeof buf,"%s %s RTSP/1.0\r\nCSeq: %d\r\nUser-Agent: SnowAir/0.8\r\n%s%sContent-Length: %d\r\n\r\n%s",
 method,s->url,++s->cseq,s->session,extra,(int)strlen(body),body);
 s->code=0;
 return n>0 && n<(int)sizeof buf && sa_write(s->rt,buf,n) && sa_read(s->rt,reply,4096) &&
 sscanf(reply,"RTSP/1.0 %d",&s->code)==1 && s->code==200;
}
static int sa_air(SATx *s,int port){
 char reply[4096],b[1024];
 s->rt=sa_socket(SOCK_STREAM);
 if(!sa_connect(s->rt,s->target,port))return 0;
 s->timing=sa_socket(SOCK_DGRAM);s->control=sa_socket(SOCK_DGRAM);
 int tp=sa_bind(s->timing,s->local),cp=sa_bind(s->control,s->local);
 if(!tp||!cp)return 0;
 s->ssrc=arc4random();s->stamp=arc4random();s->first=1;
 snprintf(s->url,sizeof s->url,"rtsp://%s/%u",s->local,s->ssrc);
 snprintf(b,sizeof b,"v=0\r\no=SnowAir %u 0 IN IP4 %s\r\ns=SnowAir\r\nc=IN IP4 %s\r\nt=0 0\r\nm=audio 0 RTP/AVP 96\r\na=rtpmap:96 L16/44100/2\r\n",s->ssrc,s->local,inet_ntoa(s->target.sin_addr));
 if(!sa_request(s,"ANNOUNCE","Content-Type: application/sdp\r\n",b,reply))return 0;
 snprintf(b,sizeof b,"Transport: RTP/AVP/UDP;unicast;mode=record;control_port=%d;timing_port=%d\r\n",cp,tp);
 if(!sa_request(s,"SETUP",b,"",reply))return 0;
 char *a=strstr(reply,"server_port="),*c=strstr(reply,"control_port="),*h=strstr(reply,"Session:");
 if(!a||!c||!h)return 0;
 char token[64];if(sscanf(h+8," %63[^;\r\n ]",token)!=1)return 0;
 snprintf(s->session,sizeof s->session,"Session: %s\r\n",token);
 if(!sa_connect(s->control,s->target,atoi(c+13))||!sa_connect(s->media,s->target,atoi(a+12)))return 0;
 snprintf(b,sizeof b,"Range: npt=0-\r\nRTP-Info: seq=0;rtptime=%u\r\n",s->stamp);
 return sa_request(s,"RECORD",b,"",reply);
}
static void sa_clock(SATx *s){
 unsigned char q[64],r[32]={0x80,0xd3,0,7};
 struct sockaddr_in from;socklen_t len=sizeof from;
 int n=recvfrom(s->timing,q,sizeof q,MSG_DONTWAIT,(struct sockaddr*)&from,&len);
 if(n==32 && (q[1]&127)==82 && from.sin_addr.s_addr==s->target.sin_addr.s_addr){
  memcpy(r+8,q+24,8);sa_ntp(r+16);sa_ntp(r+24);
  sendto(s->timing,r,32,0,(struct sockaddr*)&from,len);
 }
}
static int sa_push(SATx *s,int mode,const unsigned char *pcm){
 unsigned char b[1500]={0};
 if(mode==0){
  memcpy(b,"VBAN",4);b[4]=3;b[5]=239;b[6]=1;b[7]=1;
  memcpy(b+8,"Stream1",7);
  for(int j=0;j<4;j++)b[24+j]=s->seq>>(8*j);
  memcpy(b+28,pcm,960);s->seq++;return send(s->media,b,988,0)==988;
 }
 int off=mode==1?12:0;
 for(int i=0;i<1408;i++)b[off+i]=pcm[i^1];
 if(mode==2)return sa_write(s->media,b,1408);
 if(s->seq%125==0){
  unsigned char sync[20]={0x80,0xd4,0,7};
  if(s->first)sync[0]=0x90;
  sa32(sync+4,s->stamp-88200);sa_ntp(sync+8);sa32(sync+16,s->stamp);
  send(s->control,sync,20,0);
 }
 b[0]=128;b[1]=s->first?224:96;s->first=0;b[2]=s->seq>>8;b[3]=s->seq;
 sa32(b+4,s->stamp);sa32(b+8,s->ssrc);
 s->seq++;s->stamp+=352;return send(s->media,b,1420,0)==1420;
}
