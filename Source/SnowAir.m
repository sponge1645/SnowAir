#import <Cocoa/Cocoa.h>
#include <unistd.h>
#include <string.h>
#import <SystemConfiguration/SystemConfiguration.h>

static NSString *ComputerName(void) {
 NSString *name = [(NSString *)SCDynamicStoreCopyComputerName(NULL,NULL) autorelease];
 if (![name length]) name = [[NSProcessInfo processInfo] hostName];
 // Bonjour allows 63 bytes including the 13-byte RAOP prefix.
 while ([name lengthOfBytesUsingEncoding:NSUTF8StringEncoding] > 50) {
   NSRange last = [name rangeOfComposedCharacterSequenceAtIndex:[name length]-1];
   name = [name substringToIndex:last.location];
 }
 return [name length] ? name : @"SnowAir";
}

#import <CoreAudio/CoreAudio.h>
#include "Interface.h"
static const char *routeKeys[]={"SNOW_IF_AIRPLAY","SNOW_IF_DLNA","SNOW_IF_VBAN","SNOW_IF_SCREAM"};
#include "Status.inc"
#include "Login.inc"
#include "Buffer.h"
#include "Monitor.inc"
#include "SendPanel.inc"
@interface Controller : NSObject <NSApplicationDelegate, NSNetServiceBrowserDelegate, NSMenuDelegate> {
 NSStatusItem *item;
 SASender *transmitter;
 NSMenu *channelMenu;
 NSMenuItem *loginItem, *button, *heading, *channel, *renderer;
 NSMutableDictionary *workers;
 NSMenuItem *udpRows[2];
 SnowMeter latest[5];
 int displayed;
 NSString *logPath, *networkMode;
 BOOL stopping, restart, showNetwork;
 NSNetServiceBrowser *browser;
 NSWindow *panel;
 Monitor *monitor;
 NSPipe *meterPipe;
 NSTimer *meterTimer;
 SnowMeter pending;
 size_t received;
 NSTextField *alias,*port,*volumeText,*delayText,*bufferText;
 NSSlider *volume,*delay,*bufferSize;
 NSPopUpButton *output,*mode,*routes[4];
 NSButton *fastUDP,*automatic,*ipv4,*testButton;
 NSTask *tester;
}
- (void)toggle:(id)sender;
@end
@implementation Controller
- (void)showSender:(id)sender {
 if(!transmitter) transmitter=[[SASender alloc] init];
 if(!transmitter->running){
   NSString *old=[[[transmitter->input selectedItem] representedObject] retain];
   [transmitter->input removeAllItems];
   for(NSArray *pair in [self devicesForScope:kAudioDevicePropertyScopeInput]){
    [transmitter->input addItemWithTitle:[pair objectAtIndex:0]];
    [[transmitter->input lastItem] setRepresentedObject:[pair objectAtIndex:1]];
    if([old isEqual:[pair objectAtIndex:1]] || (!old && [[pair objectAtIndex:0] hasPrefix:@"Soundflower (2ch)"])) [transmitter->input selectItem:[transmitter->input lastItem]];
   }
   [old release];
   [transmitter search:nil];
 }
 [NSApp activateIgnoringOtherApps:YES];[transmitter->window makeKeyAndOrderFront:nil];
}
- (NSArray *)channels {
 NSString *value=[[NSUserDefaults standardUserDefaults] stringForKey:@"SnowChannels"];
 NSArray *saved=[value componentsSeparatedByString:@","];
 NSMutableArray *result=[NSMutableArray array];
 for(NSString *key in [NSArray arrayWithObjects:@"airplay",@"dlna",@"vban",@"scream",nil])
   if([saved containsObject:key]) [result addObject:key];
 return [result count]?result:[NSArray arrayWithObjects:@"airplay",@"dlna",nil];
}
// AirPlay and DLNA share their original priority logic. Each UDP receiver
// needs its own renderer state, audio queue and socket.
- (NSArray *)workerModes {
 NSArray *keys=[self channels];
 NSMutableArray *modes=[NSMutableArray arrayWithArray:keys];
 if([keys containsObject:@"airplay"] && [keys containsObject:@"dlna"])
   [modes replaceObjectsInRange:NSMakeRange(0,2) withObjectsFromArray:[NSArray arrayWithObject:@"both"]];
 return modes;
}
- (void)refreshChannels {
 NSArray *keys=[self channels];
 for(NSMenuItem *choice in [channelMenu itemArray]) {
   BOOL on=[keys containsObject:[choice representedObject]];
   [choice setState:on?NSOnState:NSOffState];
   [choice setEnabled:!on || [keys count]>1];
 }
 [channel setHidden:![keys containsObject:@"airplay"]];
 [renderer setHidden:![keys containsObject:@"dlna"]];
 [udpRows[0] setHidden:![keys containsObject:@"vban"]];
 [udpRows[1] setHidden:![keys containsObject:@"scream"]];
}
- (void)selectChannels:(NSMenuItem *)sender {
 NSString *key=[sender representedObject];
 NSMutableArray *keys=[NSMutableArray arrayWithArray:[self channels]];
 if([keys containsObject:key]) [keys removeObject:key]; else [keys addObject:key];
 if(![keys count]) return;
 NSUserDefaults *prefs=[NSUserDefaults standardUserDefaults];
 [prefs setObject:[keys componentsJoinedByString:@","] forKey:@"SnowChannels"];
 [prefs synchronize];
 [self refreshChannels];
 // Reuse the existing asynchronous stop/restart path. If another selection
 // arrives before the worker exits, the next launch reads the latest choice.
 if(workers && !stopping){
   restart=YES;
   [self toggle:nil];
 }
}
- (void)addChannelMenu:(NSMenu *)menu {
 NSMenuItem *parent=[menu addItemWithTitle:@"Каналы" action:NULL keyEquivalent:@""];
 channelMenu=[[[NSMenu alloc] initWithTitle:@"Каналы"] autorelease];
 [channelMenu setAutoenablesItems:NO];
 [parent setSubmenu:channelMenu];
 NSArray *labels=[NSArray arrayWithObjects:@"AirPlay",@"UPnP / DLNA",@"VBAN",@"Scream",nil];
 NSArray *keys=[NSArray arrayWithObjects:@"airplay",@"dlna",@"vban",@"scream",nil];
 for(NSUInteger i=0;i<[labels count];i++){
   NSMenuItem *choice=[channelMenu addItemWithTitle:[labels objectAtIndex:i] action:@selector(selectChannels:) keyEquivalent:@""];
   [choice setRepresentedObject:[keys objectAtIndex:i]];
   [choice setTarget:self];
 }
 [self refreshChannels];
}
#include "Settings.inc"
#include "Network.inc"
- (void)pollMeter:(NSTimer *)timer {
 if(!meterPipe) return;
 double now=0;
 BOOL fresh[5]={0};
 int fd=[[meterPipe fileHandleForReading] fileDescriptor];
 for(int i=0;i<32;i++){
   ssize_t count=read(fd,(char*)&pending+received,sizeof pending-received);
   if(count<=0) break;
   received+=count;
   if(received==sizeof pending){
     if(pending.kind>=0 && pending.kind<=4){
       latest[pending.kind]=pending;
       fresh[pending.kind]=YES;
       now=fmax(now,pending.time);
     }
     received=0;
   }
 }
 // Prefer audible PCM over a continuous silent Windows stream.
 if(!now) return;
 int best=0, score=-1;
 for(int i=1;i<=4;i++){
   SnowMeter m=latest[i];
   if(!m.kind || now-m.time>.45) continue;
   int rank=now-m.pcm<.35 ? (fmax(m.peak[0],m.peak[1])>.001?3:2) : now-m.rx<.5?1:0;
   if(rank>score){best=i;score=rank;}
 }
 if(fresh[best] || best!=displayed){
   displayed=best;
   [monitor sample:latest[best]];
 }
}
- (void)stopMeter {
 memset(latest,0,sizeof latest); displayed=0;
 [meterTimer invalidate]; meterTimer=nil;
 [meterPipe release]; meterPipe=nil; received=0;
 [monitor reset:NO];
}
- (void)ended:(NSNotification *)note {
 if ([note object]==tester) {
   int status=[tester terminationStatus];[tester release];tester=nil;
   [testButton setEnabled:YES];
   if(status) NSRunAlertPanel(@"SnowAir",@"Тест не удался (код %d). Проверьте аудиовыход.",@"OK",nil,nil,status);
   return;
 }
 NSArray *keys=[workers allKeysForObject:[note object]];
 if(![keys count]) return;
 [workers removeObjectForKey:[keys objectAtIndex:0]];
 if(!stopping) [item setTitle:@" !"];
 if([workers count]) return;
 [workers release]; workers=nil;
 [self stopMeter];
 [item setTitle:stopping ? @" ○" : @" !"];
 [button setTitle:@"Запустить приёмник"];
 [button setEnabled:YES];
 if(restart){restart=NO;[self toggle:nil];}
}
- (void)terminateWorkers {
 for(NSTask *worker in [workers allValues])
   if([worker isRunning]) [worker terminate];
}
- (void)toggle:(id)sender {
 if (workers) {
   stopping=YES; [button setEnabled:NO];
   [self terminateWorkers];
   return;
 }
 stopping=NO;
 workers=[[NSMutableDictionary alloc] init];
 NSDictionary *settings=[self saved];

 [networkMode release];
 networkMode=[[NSString alloc] initWithFormat:@"%@ · %@",([[settings objectForKey:@"ipv4"] boolValue] || [[[settings objectForKey:@"routes"] objectForKey:@"SNOW_IF_AIRPLAY"] length])?@"IPv4":@"IPv4/IPv6",[[settings objectForKey:@"auto"] boolValue]?@"авто":[settings objectForKey:@"port"]];
 [[NSFileManager defaultManager] createFileAtPath:logPath contents:nil attributes:nil];
 NSFileHandle *log=[NSFileHandle fileHandleForWritingAtPath:logPath];
 meterPipe=[[NSPipe alloc] init];
 fcntl([[meterPipe fileHandleForReading] fileDescriptor],F_SETFL,O_NONBLOCK);
 if(!monitor) monitor=[[Monitor alloc] initWithFrame:NSMakeRect(490,15,450,532)];
 [monitor reset:YES];
 [item setTitle:@""];
 // Share the write handle explicitly. Each atomic record fits in PIPE_BUF.
 for(NSString *key in [self workerModes]){
   NSTask *worker=[[[NSTask alloc] init] autorelease];
   [self prepare:worker values:settings test:NO];
   if(log) [worker setStandardError:log];
   [worker setStandardOutput:[meterPipe fileHandleForWriting]];
   NSMutableDictionary *env=[NSMutableDictionary dictionaryWithDictionary:[worker environment]];
   [env setObject:key forKey:@"SNOW_CHANNELS"];
   [env setObject:@"1" forKey:@"SNOW_METER"];
   [worker setEnvironment:env];
   @try {
     [worker launch];
     [workers setObject:worker forKey:key];
   } @catch(NSException *ex){
     [item setTitle:@" !"];
     NSLog(@"SnowAir %@ %@",key,[ex reason]);
   }
 }
 [[meterPipe fileHandleForWriting] closeFile];
 if([workers count]){
   meterTimer=[NSTimer scheduledTimerWithTimeInterval:0.1 target:self selector:@selector(pollMeter:) userInfo:nil repeats:YES];
   [button setTitle:@"Остановить приёмник"];
 } else {
   [workers release];workers=nil;
   [self stopMeter];
 }
 [log closeFile];
}
- (void)addLoginItem:(NSMenu *)menu {
 loginItem=[menu addItemWithTitle:@"Запустить при старте системы" action:@selector(toggleLogin:) keyEquivalent:@""];
 [loginItem setTarget:self];
}
- (LoginState)loginStatus { return LoginStatus(); }
- (BOOL)setLoginEnabled:(BOOL)enabled error:(NSError **)error {
 return SetLoginEnabled(enabled,error);
}
- (void)refreshLogin {
 LoginState state=[self loginStatus];
 [loginItem setState:state==LoginOn ? NSOnState : (state==LoginApproval ? NSMixedState : NSOffState)];
 [loginItem setToolTip:state==LoginApproval ? @"Нужно разрешение в настройках системы." :
   @"Открывать SnowAir при входе в вашу учётную запись."];
}
- (void)toggleLogin:(id)sender {
 LoginState state=[self loginStatus];
 BOOL enable=state!=LoginOn;
#ifdef SNOW_MODERN
 if(state==LoginApproval){
   [NSApp activateIgnoringOtherApps:YES];
   NSInteger answer=NSRunAlertPanel(@"Автозапуск SnowAir",
     @"Разрешите SnowAir в разделе «Объекты входа» системных настроек.",
     @"Открыть настройки",@"Отмена",@"Убрать из автозапуска");
   if(answer==NSAlertDefaultReturn) [SMAppService openSystemSettingsLoginItems];
   if(answer!=NSAlertOtherReturn) return;
   enable=NO;
 }
#endif
 NSError *error=nil;
 BOOL ok=[self setLoginEnabled:enable error:&error];
 [self refreshLogin];
#ifdef SNOW_MODERN
 if(enable && [loginItem state]==NSMixedState){
   [NSApp activateIgnoringOtherApps:YES];
   if(NSRunAlertPanel(@"Автозапуск SnowAir",
       @"Для запуска при входе разрешите SnowAir в разделе «Объекты входа».",
       @"Открыть настройки",@"Позже",nil)==NSAlertDefaultReturn)
     [SMAppService openSystemSettingsLoginItems];
   return;
 }
#endif
 if(!ok){
   [NSApp activateIgnoringOtherApps:YES];
   NSRunAlertPanel(@"Не удалось изменить автозапуск SnowAir",@"%@",@"OK",nil,nil,
     [error localizedDescription] ?: @"Проверьте список объектов входа в системных настройках.");
 }
}
- (void)menuNeedsUpdate:(NSMenu *)menu {
 [self refreshLogin];
 NSString *label=@"UPnP / DLNA";
 for(int i=0;i<2;i++){
   NSString *key=i?@"scream":@"vban";
   SnowMeter m=latest[i?SnowScream:SnowVBAN];
   NSString *status=!workers || stopping?@"Остановлен":![workers objectForKey:key]?@"Недоступен":
     m.rx && m.time-m.rx<.5?@"Приём":@"Ожидание";
   [udpRows[i] setTitle:[NSString stringWithFormat:@"%@ · %@",i?@"Scream · UDP 4010":@"VBAN · UDP 6980",status]];
 }
 if(!workers || stopping) { [channel setTitle:@"AirPlay · остановлен"]; [renderer setTitle:@"UPnP / DLNA · остановлен"]; return; }
 NSFileHandle *file=[NSFileHandle fileHandleForReadingAtPath:logPath];
 unsigned long long size=[file seekToEndOfFile];
 [file seekToFileOffset:size>32768 ? size-32768 : 0];
 NSData *data=[file readDataToEndOfFile]; [file closeFile];
 if(!data) return;
 NSString *log=[[[NSString alloc] initWithData:data encoding:NSISOLatin1StringEncoding] autorelease];
 NSString *state=@"Ожидание";
 NSString *upnp=@"Ожидание";
 for(NSString *line in [log componentsSeparatedByString:@"\n"]){
   if([line rangeOfString:@"SnowAir: UPnP "].location!=NSNotFound){
     if([line rangeOfString:@"unavailable"].location!=NSNotFound) upnp=@"Недоступен";
     if([line rangeOfString:@"connecting"].location!=NSNotFound) upnp=@"Подключение…";
     if([line rangeOfString:@"buffering"].location!=NSNotFound) upnp=@"Заполнение буфера…";
     if([line rangeOfString:@"playing PCM"].location!=NSNotFound) upnp=@"Воспроизведение";
     if([line rangeOfString:@"paused"].location!=NSNotFound) upnp=@"Пауза";
     if([line rangeOfString:@"stopped"].location!=NSNotFound) upnp=@"Ожидание";
     if([line rangeOfString:@"failed"].location!=NSNotFound) upnp=@"Ошибка потока";
   }
   if([line rangeOfString:@"SnowAir: AirPlay playing"].location!=NSNotFound) state=@"Воспроизведение";
   if([line rangeOfString:@"SnowAir: AirPlay unavailable"].location!=NSNotFound) state=@"Нет интерфейса";
   if([line rangeOfString:@"SnowAir: AirPlay stopped"].location!=NSNotFound) state=@"Ожидание";
   if([line rangeOfString:@"timing destination"].location!=NSNotFound) state=@"Синхронизация…";
   if([line rangeOfString:@"No route to host"].location!=NSNotFound) state=@"Нет маршрута UDP";
   if([line rangeOfString:@"localNetworkDenied"].location!=NSNotFound) state=@"macOS запретила локальную сеть";
   if([line rangeOfString:@"UDP timing reply received"].location!=NSNotFound) state=@"Есть ответ UDP";
   if([line rangeOfString:@"first nonzero PCM"].location!=NSNotFound) state=@"Воспроизведение";
 }
 NSRange marker=[log rangeOfString:@"SnowAir RTSP port " options:NSBackwardsSearch];
 int activePort=marker.location==NSNotFound ? 0 : [[log substringFromIndex:NSMaxRange(marker)] intValue];
 NSString *activeMode=activePort ? [NSString stringWithFormat:@"%@ · %d",[[networkMode componentsSeparatedByString:@" · "] objectAtIndex:0],activePort] : networkMode;
 if(![workers objectForKey:@"both"]){
   if(![workers objectForKey:@"airplay"]) state=@"Недоступен";
   if(![workers objectForKey:@"dlna"]) upnp=@"Недоступен";
 }
 [channel setTitle:[NSString stringWithFormat:@"AirPlay · %@ · %@",activeMode,state]];
 [renderer setTitle:[NSString stringWithFormat:@"%@ · %@",label,upnp]];
}
- (void)showLog:(id)sender {[[NSWorkspace sharedWorkspace] openFile:logPath];}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
 logPath=[[@"~/Library/Logs/SnowAir.log" stringByExpandingTildeInPath] copy];
 item=[[[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength] retain];
 [item setHighlightMode:YES];[item setImage:BroadcastIcon()];
 NSMenu *menu=[[NSMenu alloc] initWithTitle:@"SnowAir"];
 [menu setAutoenablesItems:NO]; [menu setDelegate:self];
 heading=[menu addItemWithTitle:@"" action:NULL keyEquivalent:@""];
 [heading setEnabled:NO];
 channel=[menu addItemWithTitle:@"Запуск…" action:NULL keyEquivalent:@""];
 [channel setEnabled:NO];
 renderer=[menu addItemWithTitle:@"UPnP / DLNA · Запуск…" action:NULL keyEquivalent:@""];
 [renderer setEnabled:NO];
 for(int i=0;i<2;i++){
   udpRows[i]=[menu addItemWithTitle:@"UDP" action:NULL keyEquivalent:@""];
   [udpRows[i] setEnabled:NO];
 }
 [menu addItem:[NSMenuItem separatorItem]];
 [self addChannelMenu:menu];
 [self addLoginItem:menu];
 [[menu addItemWithTitle:@"Передатчик…" action:@selector(showSender:) keyEquivalent:@"t"] setTarget:self];
 [[menu addItemWithTitle:@"Настройки…" action:@selector(settings:) keyEquivalent:@","] setTarget:self];
 button=[menu addItemWithTitle:@"Запустить приёмник" action:@selector(toggle:) keyEquivalent:@""];
 [button setTarget:self];
 [[menu addItemWithTitle:@"Проверить Bonjour (AirPlay)…" action:@selector(checkNetwork:) keyEquivalent:@""] setTarget:self];
 [[menu addItemWithTitle:@"Открыть журнал" action:@selector(showLog:) keyEquivalent:@""] setTarget:self];
 [menu addItem:[NSMenuItem separatorItem]];
 [[menu addItemWithTitle:@"Выйти из SnowAir" action:@selector(terminate:) keyEquivalent:@"q"] setTarget:NSApp];
 [item setMenu:menu]; [menu release];
 [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(ended:) name:NSTaskDidTerminateNotification object:nil];
 if (NSAppKitVersionNumber >= 2560) [self checkNetwork:nil];
 [self toggle:nil];
}
- (void)applicationWillTerminate:(NSNotification *)note {
 [transmitter halt];
 [self stopBrowse];
 restart=NO; if([tester isRunning]) [tester terminate];
 [self terminateWorkers];
}
@end
#include "Receiver.inc"
int main(int argc,char **argv){
 // Use the bundle's main executable for both roles. Keep Shairport's signal
 // handlers, exit hooks and audio threads isolated from the Cocoa event loop.
 if(argc>1 && strcmp(argv[1],"--snow-receiver")==0){
   argv[1]=argv[0];
   meter_start();
   fprintf(stderr,"SnowAir 0.8.1: integrated receiver, pid %d, IPv4 only %s, manual port %s, channels %s\n",
     (int)getpid(),getenv("SNOW_IPV4")?"yes":"no",getenv("SNOW_MANUAL")?"yes":"no",
     getenv("SNOW_CHANNELS")?getenv("SNOW_CHANNELS"):"both");
   return run_receiver(argc-1,argv+1);
 }
 NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
 [NSApplication sharedApplication];
 Controller *delegate=[[Controller alloc] init];
 [NSApp setDelegate:delegate]; [NSApp run];
 [delegate release]; [pool drain]; return 0;
}
