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
@interface Controller : NSObject <NSApplicationDelegate, NSNetServiceBrowserDelegate> {
 NSStatusItem *item;
 NSMenuItem *button, *heading;
 NSTask *task;
 NSString *logPath;
 BOOL stopping, restart, showNetwork;
 NSNetServiceBrowser *browser;
 NSWindow *panel;
 NSTextField *alias,*port,*volumeText,*delayText;
 NSSlider *volume,*delay;
 NSPopUpButton *output,*mode;
 NSButton *automatic,*ipv4,*testButton;
 NSTask *tester;
}
@end
@implementation Controller
#include "Settings.inc"
#include "Network.inc"
- (void)ended:(NSNotification *)note {
 if ([note object]==tester) {
   int status=[tester terminationStatus];[tester release];tester=nil;
   [testButton setEnabled:YES];
   if(status) NSRunAlertPanel(@"SnowAir",@"Тест не удался (код %d). Проверьте аудиовыход.",@"OK",nil,nil,status);
   return;
 }
 if ([note object]!=task) return;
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
 [self prepare:task values:[self saved] test:NO];
 [[NSFileManager defaultManager] createFileAtPath:logPath contents:nil attributes:nil];
 NSFileHandle *log=[NSFileHandle fileHandleForWritingAtPath:logPath];
 if(log){[task setStandardError:log]; [task setStandardOutput:log];}
 @try {
   [task launch];
   [item setTitle:@""];
   [button setTitle:@"Остановить приёмник"];
 } @catch(NSException *ex){
   [task release]; task=nil; [item setTitle:@" !"];
   NSRunAlertPanel(@"SnowAir",@"%@",@"OK",nil,nil,[ex reason]);
 }
 [log closeFile];
}
- (void)showLog:(id)sender {[[NSWorkspace sharedWorkspace] openFile:logPath];}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
 logPath=[[@"~/Library/Logs/SnowAir.log" stringByExpandingTildeInPath] copy];
 item=[[[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength] retain];
 [item setHighlightMode:YES];[item setImage:BroadcastIcon()];
 NSMenu *menu=[[NSMenu alloc] initWithTitle:@"SnowAir"];
 [menu setAutoenablesItems:NO];
 heading=[menu addItemWithTitle:@"" action:NULL keyEquivalent:@""];
 [heading setEnabled:NO];
 [menu addItem:[NSMenuItem separatorItem]];
 [[menu addItemWithTitle:@"Настройки…" action:@selector(settings:) keyEquivalent:@","] setTarget:self];
 button=[menu addItemWithTitle:@"Запустить приёмник" action:@selector(toggle:) keyEquivalent:@""];
 [button setTarget:self];
 [[menu addItemWithTitle:@"Проверить локальную сеть…" action:@selector(checkNetwork:) keyEquivalent:@""] setTarget:self];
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
extern int snow_receiver_main(int argc, char **argv);
int main(int argc,char **argv){
 // Use the bundle's main executable for both roles. Keep Shairport's signal
 // handlers, exit hooks and audio threads isolated from the Cocoa event loop.
 if(argc>1 && strcmp(argv[1],"--snow-receiver")==0){
   argv[1]=argv[0];
   fprintf(stderr,"SnowAir 0.2.5: integrated receiver, pid %d, IPv4 only %s, manual port %s\n",
     (int)getpid(),getenv("SNOW_IPV4")?"yes":"no",getenv("SNOW_MANUAL")?"yes":"no");
   return snow_receiver_main(argc-1,argv+1);
 }
 NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
 [NSApplication sharedApplication];
 Controller *delegate=[[Controller alloc] init];
 [NSApp setDelegate:delegate]; [NSApp run];
 [delegate release]; [pool drain]; return 0;
}
