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
#include "Status.inc"
#include "Login.inc"
#include "Buffer.h"
#include "Monitor.inc"
@interface Controller : NSObject <NSApplicationDelegate, NSNetServiceBrowserDelegate, NSMenuDelegate> {
 NSStatusItem *item;
 NSMenu *channelMenu;
 NSMenuItem *loginItem, *button, *heading, *channel, *renderer;
 NSTask *task;
 NSString *logPath, *networkMode;
 BOOL stopping, restart, showNetwork;
 NSNetServiceBrowser *browser;
 NSWindow *panel;
 Monitor *monitor;
 NSPipe *meterPipe,*commands;
 NSButton *purge;
 NSTimer *meterTimer;
 SnowMeter pending;
 size_t received;
 NSTextField *alias,*port,*volumeText,*delayText,*bufferText;
 NSSlider *volume,*delay,*bufferSize;
 NSPopUpButton *output,*mode;
 NSButton *automatic,*ipv4,*testButton;
 NSTask *tester;
}
- (void)toggle:(id)sender;
@end
@implementation Controller
- (NSString *)channels {
 NSString *value=[[NSUserDefaults standardUserDefaults] stringForKey:@"SnowChannels"];
 if([value isEqual:@"scream"] || [value isEqual:@"vban"] || [value isEqualToString:@"airplay"] || [value isEqualToString:@"dlna"]) return value;
 return @"both";
}
- (void)refreshChannels {
 NSString *selected=[self channels];
 for(NSMenuItem *choice in [channelMenu itemArray])
   [choice setState:[[choice representedObject] isEqual:selected] ? NSOnState : NSOffState];
 [channel setHidden:!([selected isEqual:@"both"] || [selected isEqual:@"airplay"])];
 [renderer setHidden:[selected isEqualToString:@"airplay"]];
}
- (void)selectChannels:(NSMenuItem *)sender {
 NSString *value=[sender representedObject];
 if([value isEqual:[self channels]]) return;
 NSUserDefaults *prefs=[NSUserDefaults standardUserDefaults];
 [prefs setObject:value forKey:@"SnowChannels"];
 [prefs synchronize];
 [self refreshChannels];
 // Reuse the existing asynchronous stop/restart path. If another selection
 // arrives before the worker exits, the next launch reads the latest choice.
 if(task && !stopping){
   restart=YES;
   [self toggle:nil];
 }
}
- (void)addChannelMenu:(NSMenu *)menu {
 NSMenuItem *parent=[menu addItemWithTitle:@"Каналы" action:NULL keyEquivalent:@""];
 channelMenu=[[[NSMenu alloc] initWithTitle:@"Каналы"] autorelease];
 [channelMenu setAutoenablesItems:NO];
 [parent setSubmenu:channelMenu];
 NSArray *labels=[NSArray arrayWithObjects:@"AirPlay + UPnP / DLNA",@"Только AirPlay",@"Только UPnP / DLNA",@"Только Scream",@"Только VBAN",nil];
 NSArray *keys=[NSArray arrayWithObjects:@"both",@"airplay",@"dlna",@"scream",@"vban",nil];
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
 int fd=[[meterPipe fileHandleForReading] fileDescriptor];
 for(int i=0;i<32;i++){
   ssize_t count=read(fd,(char*)&pending+received,sizeof pending-received);
   if(count<=0) break;
   received+=count;
   if(received==sizeof pending){
     if(pending.kind>=0 && pending.kind<=4) [monitor sample:pending];
     received=0;
   }
 }
}
- (void)stopMeter {
 [meterTimer invalidate]; meterTimer=nil;
 [purge setEnabled:NO];
 [commands release]; commands=nil;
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
 if ([note object]!=task) return;
 [self stopMeter];
 [item setTitle:stopping ? @" ○" : @" !"];
 [button setTitle:@"Запустить приёмник"];
 [button setEnabled:YES];
 [task release]; task=nil;
 if(restart){restart=NO;[self toggle:nil];}
}
- (void)toggle:(id)sender {
 if (task) {
   stopping=YES; [button setEnabled:NO];
   if ([task isRunning]) [task terminate];
   return;
 }
 stopping=NO;
 task=[[NSTask alloc] init];
 NSDictionary *settings=[self saved];
 [self prepare:task values:settings test:NO];
 [networkMode release];
 networkMode=[[NSString alloc] initWithFormat:@"%@ · %@",[[settings objectForKey:@"ipv4"] boolValue]?@"IPv4":@"IPv4/IPv6",[[settings objectForKey:@"auto"] boolValue]?@"авто":[settings objectForKey:@"port"]];
 [[NSFileManager defaultManager] createFileAtPath:logPath contents:nil attributes:nil];
 NSFileHandle *log=[NSFileHandle fileHandleForWritingAtPath:logPath];
 if(log) [task setStandardError:log];
 meterPipe=[[NSPipe alloc] init];
 fcntl([[meterPipe fileHandleForReading] fileDescriptor],F_SETFL,O_NONBLOCK);
 [task setStandardOutput:meterPipe];
 NSMutableDictionary *env=[NSMutableDictionary dictionaryWithDictionary:[task environment]];
 [env setObject:@"1" forKey:@"SNOW_METER"];
 if([[self channels] isEqual:@"scream"] || [[self channels] isEqual:@"vban"]){
   commands=[[NSPipe alloc] init];
   fcntl([[commands fileHandleForWriting] fileDescriptor],F_SETFL,O_NONBLOCK);
   [env setObject:@"1" forKey:@"SNOW_RESET_PIPE"];
   [task setStandardInput:commands];
 }
 [task setEnvironment:env];
 if(!monitor) monitor=[[Monitor alloc] initWithFrame:NSMakeRect(490,15,450,410)];
 [monitor reset:YES];
 @try {
   [task launch];
   [purge setEnabled:commands!=nil];
   meterTimer=[NSTimer scheduledTimerWithTimeInterval:0.1 target:self selector:@selector(pollMeter:) userInfo:nil repeats:YES];
   [item setTitle:@""];
   [button setTitle:@"Остановить приёмник"];
 } @catch(NSException *ex){
   [self stopMeter]; [task release]; task=nil; [item setTitle:@" !"];
   NSRunAlertPanel(@"SnowAir",@"%@",@"OK",nil,nil,[ex reason]);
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
 NSString *label=[[self channels] isEqual:@"scream"] ? @"Scream · UDP 4010" : [[self channels] isEqual:@"vban"] ? @"VBAN · UDP 6980" : @"UPnP / DLNA";
 if(![task isRunning]) { [channel setTitle:@"AirPlay · остановлен"]; [renderer setTitle:[label stringByAppendingString:@" · остановлен"]]; return; }
 NSFileHandle *file=[NSFileHandle fileHandleForReadingAtPath:logPath];
 unsigned long long size=[file seekToEndOfFile];
 [file seekToFileOffset:size>32768 ? size-32768 : 0];
 NSData *data=[file readDataToEndOfFile]; [file closeFile];
 if(!data) return;
 NSString *log=[[[NSString alloc] initWithData:data encoding:NSISOLatin1StringEncoding] autorelease];
 NSString *state=@"Ожидание";
 NSString *upnp=@"Ожидание";
 for(NSString *line in [log componentsSeparatedByString:@"\n"]){
   if([line rangeOfString:@"SnowAir: UPnP "].location!=NSNotFound || [line rangeOfString:@"SnowAir: Scream "].location!=NSNotFound || [line rangeOfString:@"SnowAir: VBAN "].location!=NSNotFound){
     if([line rangeOfString:@"unavailable"].location!=NSNotFound) upnp=@"Недоступен";
     if([line rangeOfString:@"connecting"].location!=NSNotFound) upnp=@"Подключение…";
     if([line rangeOfString:@"buffering"].location!=NSNotFound) upnp=@"Заполнение буфера…";
     if([line rangeOfString:@"playing PCM"].location!=NSNotFound) upnp=@"Воспроизведение";
     if([line rangeOfString:@"paused"].location!=NSNotFound) upnp=@"Пауза";
     if([line rangeOfString:@"stopped"].location!=NSNotFound) upnp=@"Ожидание";
     if([line rangeOfString:@"failed"].location!=NSNotFound) upnp=@"Ошибка потока";
   }
   if([line rangeOfString:@"SnowAir: AirPlay playing"].location!=NSNotFound) state=@"Воспроизведение";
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
 [menu addItem:[NSMenuItem separatorItem]];
 [self addChannelMenu:menu];
 [self addLoginItem:menu];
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
 [self stopBrowse];
 restart=NO; if([tester isRunning]) [tester terminate];
 if([task isRunning]) [task terminate];
}
@end
#include "Receiver.inc"
int main(int argc,char **argv){
 // Use the bundle's main executable for both roles. Keep Shairport's signal
 // handlers, exit hooks and audio threads isolated from the Cocoa event loop.
 if(argc>1 && strcmp(argv[1],"--snow-receiver")==0){
   argv[1]=argv[0];
   meter_start();
   fprintf(stderr,"SnowAir 0.7.1: integrated receiver, pid %d, IPv4 only %s, manual port %s, channels %s\n",
     (int)getpid(),getenv("SNOW_IPV4")?"yes":"no",getenv("SNOW_MANUAL")?"yes":"no",
     getenv("SNOW_CHANNELS")?getenv("SNOW_CHANNELS"):"both");
   return run_receiver(argc-1,argv+1);
 }
 signal(SIGPIPE,SIG_IGN);
 NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
 [NSApplication sharedApplication];
 Controller *delegate=[[Controller alloc] init];
 [NSApp setDelegate:delegate]; [NSApp run];
 [delegate release]; [pool drain]; return 0;
}
