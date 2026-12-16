#import <Cocoa/Cocoa.h>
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

@interface Controller : NSObject <NSApplicationDelegate> {
 NSStatusItem *item;
 NSMenuItem *button, *heading;
 NSTask *task;
 NSString *logPath;
 BOOL stopping;
}
@end
@implementation Controller
- (void)ended:(NSNotification *)note {
 if ([note object]!=task) return;
 [item setTitle:stopping ? @"Air ○" : @"Air !"];
 [button setTitle:@"Запустить приёмник"];
 [button setEnabled:YES];
 [task release]; task=nil;
}
- (void)toggle:(id)sender {
 if (task) {
   stopping=YES; [button setEnabled:NO];
   if ([task isRunning]) [task terminate];
   return;
 }
 stopping=NO;
 task=[[NSTask alloc] init];
 [task setLaunchPath:[[[NSBundle mainBundle] executablePath] stringByAppendingString:@".receiver"]];
 NSString *name = ComputerName();
 [heading setTitle:[name stringByAppendingString:@"  ·  AirPlay 1"]];
 [task setArguments:[NSArray arrayWithObjects:@"-a",name,@"-v",nil]];
 [[NSFileManager defaultManager] createFileAtPath:logPath contents:nil attributes:nil];
 NSFileHandle *log=[NSFileHandle fileHandleForWritingAtPath:logPath];
 if(log){[task setStandardError:log]; [task setStandardOutput:log];}
 @try {
   [task launch];
   [item setTitle:@"Air ●"];
   [button setTitle:@"Остановить приёмник"];
 } @catch(NSException *ex){
   [task release]; task=nil; [item setTitle:@"Air !"];
   NSRunAlertPanel(@"SnowAir",@"%@",@"OK",nil,nil,[ex reason]);
 }
 [log closeFile];
}
- (void)showLog:(id)sender {[[NSWorkspace sharedWorkspace] openFile:logPath];}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
 logPath=[[@"~/Library/Logs/SnowAir.log" stringByExpandingTildeInPath] copy];
 item=[[[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength] retain];
 [item setHighlightMode:YES];
 NSMenu *menu=[[NSMenu alloc] initWithTitle:@"SnowAir"];
 [menu setAutoenablesItems:NO];
 heading=[menu addItemWithTitle:@"" action:NULL keyEquivalent:@""];
 [heading setEnabled:NO];
 button=[menu addItemWithTitle:@"Запустить приёмник" action:@selector(toggle:) keyEquivalent:@""];
 [button setTarget:self];
 [[menu addItemWithTitle:@"Открыть журнал" action:@selector(showLog:) keyEquivalent:@""] setTarget:self];
 [menu addItem:[NSMenuItem separatorItem]];
 [[menu addItemWithTitle:@"Выйти из SnowAir" action:@selector(terminate:) keyEquivalent:@"q"] setTarget:NSApp];
 [item setMenu:menu]; [menu release];
 [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(ended:) name:NSTaskDidTerminateNotification object:nil];
 [self toggle:nil];
}
- (void)applicationWillTerminate:(NSNotification *)note {
 if([task isRunning]) [task terminate];
}
@end
int main(int argc,char **argv){
 NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
 [NSApplication sharedApplication];
 Controller *delegate=[[Controller alloc] init];
 [NSApp setDelegate:delegate]; [NSApp run];
 [delegate release]; [pool drain]; return 0;
}
