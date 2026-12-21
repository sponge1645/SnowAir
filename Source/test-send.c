#include "SendWire.h"
#include <assert.h>
#include <sys/wait.h>
static int listener(int type,int *port){
 int fd=sa_socket(type); *port=sa_bind(fd,"127.0.0.1"); assert(*port);
 if(type==SOCK_STREAM)assert(!listen(fd,1));
 return fd;
}
int main(void){
 int ap,cp,rp;
 int audio=listener(SOCK_DGRAM,&ap),ctrl=listener(SOCK_DGRAM,&cp),rt=listener(SOCK_STREAM,&rp);
 SATx s={0};s.target.sin_family=AF_INET;s.target.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
 strcpy(s.local,"127.0.0.1");s.media=sa_socket(SOCK_DGRAM);
 unsigned char block[1408]={0x23,0x81},b[1600];
 assert(sa_connect(s.media,s.target,ap));assert(sa_push(&s,0,block));
 assert(recv(audio,b,sizeof b,0)==988 && !memcmp(b,"VBAN",4) && b[4]==3 && b[5]==239 && b[7]==1 && !memcmp(b+28,block,960));
 int pair[2]; assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));int old=s.media;s.media=pair[0];
 assert(sa_push(&s,2,block));assert(recv(pair[1],b,1408,MSG_WAITALL)==1408 && b[0]==129 && b[1]==35);
 s.media=old;s.seq=0;
 pid_t child=fork();assert(child>=0);
 if(!child){
  int fd=accept(rt,NULL,NULL);char req[4096],reply[500];int tp=0;
  const char *methods[]={"ANNOUNCE","SETUP","RECORD"};
  for(int i=0;i<3;i++){
   assert(sa_read(fd,req,sizeof req) && !strncmp(req,methods[i],strlen(methods[i])));
   if(i==0)assert(strstr(req,"L16/44100/2"));
   if(i==1)tp=atoi(strstr(req,"timing_port=")+12);
   int n=snprintf(reply,sizeof reply,"RTSP/1.0 200 OK\r\nSession: 1\r\nTransport: RTP/AVP/UDP;server_port=%d;control_port=%d\r\n\r\n",ap,cp);
   assert(sa_write(fd,reply,n));
  }
  int timing=sa_socket(SOCK_DGRAM);assert(sa_connect(timing,s.target,tp));
  unsigned char q[32]={128,210};q[24]=37;assert(send(timing,q,32,0)==32);
  assert(recv(timing,b,sizeof b,0)==32 && b[1]==211 && b[8]==37);
  assert(recv(ctrl,b,sizeof b,0)==20 && b[1]==212);
  assert(recv(audio,b,sizeof b,0)==1420 && b[1]==224 && b[12]==129 && b[13]==35);
  _exit(0);
 }
 assert(sa_air(&s,rp));assert(sa_push(&s,1,block));
 struct pollfd p={s.timing,POLLIN,0};assert(poll(&p,1,2000)>0);sa_clock(&s);
 int status;assert(waitpid(child,&status,0)==child && status==0);
 puts("VBAN, L16, RTSP, RTP sync and timing OK");
}
