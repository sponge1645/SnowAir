#import <AudioToolbox/AudioToolbox.h>
#import <libkern/OSAtomic.h>
#include "SendWire.h"
#include "SendDLNA.inc"
typedef struct {
 unsigned char blocks[32][1408],partial[1408];
 int len,used;
 volatile int32_t head,tail,drops,stop;
} SAQueue;
static void sa_capture(void *ctx,AudioQueueRef aq,AudioQueueBufferRef buf,const AudioTimeStamp *ts,UInt32 count,const AudioStreamPacketDescription *desc){
 SAQueue *q=ctx;
 unsigned char *src=buf->mAudioData;
 int left=buf->mAudioDataByteSize;
 while(left>0){
  int n=MIN(left,q->len-q->used);
  memcpy(q->partial+q->used,src,n);q->used+=n;src+=n;left-=n;
  if(q->used==q->len){
   int next=(q->head+1)%32;
   if(next==q->tail)q->drops++;
   else{OSMemoryBarrier();memcpy(q->blocks[q->head],q->partial,q->len);OSMemoryBarrier();q->head=next;}
   q->used=0;
  }
 }
 if(!q->stop)AudioQueueEnqueueBuffer(aq,buf,0,NULL);
}
@interface SASender : NSObject <NSWindowDelegate> {
 @public NSWindow *window; NSPopUpButton *input,*kind; NSTextField *host,*port,*status;
 NSPopUpButton *destinations;NSButton *refresh;
 NSNetServiceBrowser *finder;NSMutableArray *resolving;int generation;
 NSButton *button; SAQueue queue; BOOL running;
}
-(void)halt;
@end
#include "SendSearch.inc"
@implementation SASender
-(id)add:(Class)cls text:(NSString*)str x:(int)x y:(int)y w:(int)w {
 NSControl *v=[[[cls alloc] initWithFrame:NSMakeRect(x,y,w,26)] autorelease];
 if(cls==[NSTextField class]){
  [v setStringValue:str];
  if(x==18){[(NSTextField*)v setEditable:NO];[(NSTextField*)v setBordered:NO];[(NSTextField*)v setDrawsBackground:NO];}
 }
 [[window contentView] addSubview:v];return v;
}
-(void)change:(id)sender{
 int mode=(int)[kind indexOfSelectedItem];
 [host setStringValue:@""];[self search:nil];
 [port setEnabled:mode!=2];[port setStringValue:mode==2?@"SSDP":mode?@"5000":@"6980"];
}
-(id)init {
 if((self=[super init])){
  window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,500,352) styleMask:NSTitledWindowMask|NSClosableWindowMask backing:NSBackingStoreBuffered defer:NO];
  [window setReleasedWhenClosed:NO];[window setDelegate:self];[window setTitle:@"SnowAir — Передатчик"];[window center];
  [self add:[NSTextField class] text:@"Аудиовход" x:18 y:302 w:110];
  input=[self add:[NSPopUpButton class] text:nil x:135 y:304 w:346];
  [self add:[NSTextField class] text:@"Протокол" x:18 y:262 w:110];
  kind=[self add:[NSPopUpButton class] text:nil x:135 y:264 w:346];
  [kind addItemsWithTitles:[NSArray arrayWithObjects:@"VBAN · Stream1 · 48 кГц",@"AirPlay 1 · L16 · 44,1 кГц",@"DLNA / UPnP · L16 · 44,1 кГц",nil]];
  [kind setTarget:self];[kind setAction:@selector(change:)];
  resolving=[[NSMutableArray alloc] init];
  [self add:[NSTextField class] text:@"Приёмник" x:18 y:219 w:110];
  destinations=[self add:[NSPopUpButton class] text:nil x:135 y:221 w:254];
  [destinations setTarget:self];[destinations setAction:@selector(pick:)];
  refresh=[self add:[NSButton class] text:nil x:390 y:221 w:91];
  [refresh setTitle:@"Обновить"];[refresh setBezelStyle:NSRoundedBezelStyle];
  [refresh setTarget:self];[refresh setAction:@selector(search:)];
  [self add:[NSTextField class] text:@"IPv4 и порт" x:18 y:172 w:110];
  host=[self add:[NSTextField class] text:@"" x:135 y:174 w:247];
  port=[self add:[NSTextField class] text:@"6980" x:390 y:174 w:90];
  [host setDelegate:(id)self];[port setDelegate:(id)self];
  [self add:[NSTextField class] text:@"Для системного звука выберите Soundflower (2ch) здесь" x:18 y:133 w:470];
  [self add:[NSTextField class] text:@"и в настройках вывода Mac. Передача без шифрования." x:18 y:112 w:470];
  status=[self add:[NSTextField class] text:@"Укажите адрес устройства в локальной сети." x:18 y:73 w:470];
  button=[self add:[NSButton class] text:nil x:300 y:20 w:180];
  [button setTitle:@"Передавать"];[button setBezelStyle:NSRoundedBezelStyle];[button setTarget:self];[button setAction:@selector(toggle:)];
 }
 return self;
}
-(void)halt {[self cancelSearch];queue.stop=1;}
-(void)windowWillClose:(NSNotification*)n{[self halt];}
-(void)finish:(NSString*)text{
 [refresh setEnabled:YES];[destinations setEnabled:YES];
 running=NO;[status setStringValue:text];[button setTitle:@"Передавать"];
 [input setEnabled:YES];[kind setEnabled:YES];[host setEnabled:YES];[port setEnabled:[kind indexOfSelectedItem]!=2];
}
-(void)toggle:(id)sender{
 if(running){[self halt];[status setStringValue:@"Остановка…"];return;}
 struct in_addr a;
 NSString *ip=[host stringValue];int p=[port intValue];
 if(inet_pton(AF_INET,[ip UTF8String],&a)!=1){[status setStringValue:@"Нужен IPv4-адрес приёмника."];return;}
 unsigned v=ntohl(a.s_addr);
 if(!(v>>24==10 || v>>20==0xac1 || v>>16==0xc0a8 || v>>16==0xa9fe)){
  [status setStringValue:@"Выберите частный адрес локальной сети."];return;
 }
 if([kind indexOfSelectedItem]!=2 && (p<1||p>65535)){[status setStringValue:@"Проверьте порт."];return;}
 NSString *uid=[[input selectedItem] representedObject];
 if(!uid){[status setStringValue:@"Нет доступных аудиовходов."];return;}
 [self cancelSearch];[refresh setEnabled:NO];[destinations setEnabled:NO];
 memset(&queue,0,sizeof queue);running=YES;
 [status setStringValue:@"Подключение…"];[button setTitle:@"Остановить"];
 [input setEnabled:NO];[kind setEnabled:NO];[host setEnabled:NO];[port setEnabled:NO];
 [NSThread detachNewThreadSelector:@selector(run:) toTarget:self withObject:[NSArray arrayWithObjects:ip,uid,[NSNumber numberWithInt:p],[NSNumber numberWithInteger:[kind indexOfSelectedItem]],nil]];
}
-(void)run:(NSArray*)args{
 NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
 SATx s={0};s.rt=s.control=s.timing=s.media=-1;
 NSString *ip=[args objectAtIndex:0],*uid=[args objectAtIndex:1];
 int p=[[args objectAtIndex:2] intValue],mode=[[args objectAtIndex:3] intValue];
 int server=-1;AudioQueueRef aq=NULL;SAPlay *play=nil;
 NSString *message=@"Нет маршрута к устройству.";
 s.target.sin_family=AF_INET;inet_pton(AF_INET,[ip UTF8String],&s.target.sin_addr);
 s.media=sa_socket(SOCK_DGRAM);
 struct sockaddr_in local={0};socklen_t size=sizeof local;
 if(!sa_connect(s.media,s.target,mode==2?1900:p)||getsockname(s.media,(struct sockaddr*)&local,&size))goto done;
 if(local.sin_addr.s_addr==s.target.sin_addr.s_addr){message=@"Выберите другое устройство, чтобы избежать эха.";goto done;}
 inet_ntop(AF_INET,&local.sin_addr,s.local,sizeof s.local);
 if(mode==1 && !sa_air(&s,p)){
  message=[NSString stringWithFormat:@"AirPlay • проверьте порт и поддержку L16 (RTSP %d)",s.code];goto done;
 }
 if(mode==2){
  close(s.media);s.media=-1;
  NSURL *endpoint=sa_find(&s,ip);
  message=@"DLNA • AVTransport не найден по SSDP.";
  if(!endpoint||queue.stop)goto done;
  server=sa_socket(SOCK_STREAM);int hp=sa_bind(server,s.local);
  message=@"DLNA • нет запроса потока. Проверьте HTTP и L16.";
  if(!hp||listen(server,4))goto done;
  play=[[[SAPlay alloc] init] autorelease];play->url=[endpoint retain];
  play->uri=[[NSString alloc] initWithFormat:@"http://%s:%d/live.pcm",s.local,hp];
  [NSThread detachNewThreadSelector:@selector(play:) toTarget:play withObject:nil];
  NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:14];
  while(!queue.stop && [deadline timeIntervalSinceNow]>0){
   if(play->result<0){message=@"DLNA • устройство отклонило URI или Play.";goto done;}
   struct pollfd poller={server,POLLIN,0};if(poll(&poller,1,100)<=0)continue;
   struct sockaddr_in peer;size=sizeof peer;
   int fd=accept(server,(struct sockaddr*)&peer,&size);if(fd<0)continue;
   int yes=1;setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof yes);
   struct timeval tv={2,0};setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
   char request[4096];
   if(peer.sin_addr.s_addr==s.target.sin_addr.s_addr && sa_read(fd,request,sizeof request) &&
      (!strncmp(request,"GET /live.pcm ",14)||!strncmp(request,"HEAD /live.pcm ",15))){
    const char *header="HTTP/1.0 200 OK\r\nContent-Type: audio/L16;rate=44100;channels=2\r\nConnection: close\r\ntransferMode.dlna.org: Streaming\r\n\r\n";
    if(sa_write(fd,header,strlen(header)) && request[0]=='G'){s.media=fd;break;}
   }
   close(fd);
  }
  if(s.media<0)goto done;
 }
 if(queue.stop)goto done;
 queue.len=mode?1408:960;
 AudioStreamBasicDescription fmt={mode?44100:48000,kAudioFormatLinearPCM,kAudioFormatFlagIsSignedInteger|kAudioFormatFlagIsPacked,4,1,4,2,16,0};
 message=@"Не удалось открыть вход. Проверьте доступ и формат.";
 if(AudioQueueNewInput(&fmt,sa_capture,&queue,NULL,NULL,0,&aq)||
    AudioQueueSetProperty(aq,kAudioQueueProperty_CurrentDevice,&uid,sizeof uid))goto done;
 for(int i=0;i<5;i++){
  AudioQueueBufferRef b;
  if(AudioQueueAllocateBuffer(aq,queue.len,&b)||AudioQueueEnqueueBuffer(aq,b,0,NULL))goto done;
 }
 if(AudioQueueStart(aq,NULL))goto done;
 int peak=0;unsigned total=0;
 while(!queue.stop){
  if(mode==1)sa_clock(&s);
  if(mode==2 && play->result<0){message=@"Ошибка DLNA Play.";break;}
  if(queue.tail==queue.head){usleep(1000);continue;}
  OSMemoryBarrier();
  unsigned char *block=queue.blocks[queue.tail];
  for(int j=0;j<queue.len;j+=2){int amp=abs((int16_t)(block[j]|block[j+1]<<8));if(amp>peak)peak=amp;}
  if(!sa_push(&s,mode,block)){message=@"Поток прерван. Проверьте приёмник.";break;}
  OSMemoryBarrier();queue.tail=(queue.tail+1)%32;
  if(total++%50==0){
   NSAutoreleasePool *tick=[[NSAutoreleasePool alloc] init];
   NSString *line=[NSString stringWithFormat:@"Отправлено блоков %u   •   Пик %d%%   •   Потери входа %d",total,peak*100/32768,queue.drops];
   [status performSelectorOnMainThread:@selector(setStringValue:) withObject:line waitUntilDone:NO];peak=0;[tick drain];
  }
 }
done:
 if(aq){AudioQueueStop(aq,true);AudioQueueDispose(aq,true);}
 if(s.rt>=0 && s.session[0]){char reply[4096];sa_request(&s,"TEARDOWN","","",reply);}
 int fds[]={s.rt,s.media,s.timing,s.control,server};
 for(int i=0;i<5;i++)if(fds[i]>=0)close(fds[i]);
 [self performSelectorOnMainThread:@selector(finish:) withObject:queue.stop?@"Передача остановлена.":message waitUntilDone:NO];
 [pool drain];
}
@end
