// Run only on a clean macOS CI runner. Exercise the real Cocoa menu and
// preferences in consecutive launches without advertising on the runner LAN.
#define main snow_application_main
#include "SnowAir.m"
#undef main
#include <assert.h>
void meter_start(void) {}
int snow_udp(int vban) { abort(); }
int snow_upnp(void) { abort(); }
int snow_receiver_main(int argc, char **argv) { abort(); }

@interface MenuTest : Controller { LoginState simulated; }
- (void)exercise:(NSString *)expected select:(NSInteger)index;
@end
@implementation MenuTest
// Leave the CI account's login items untouched.
- (LoginState)loginStatus { return simulated; }
- (BOOL)setLoginEnabled:(BOOL)enabled error:(NSError **)error {
  simulated = enabled ? LoginOn : LoginOff;
  return YES;
}
- (void)toggle:(id)sender { abort(); } // Selecting while stopped must stay stopped.
- (void)checkSelection:(NSString *)expected {
  NSArray *keys=[expected componentsSeparatedByString:@","];
  assert([[self channels] isEqual:keys]);
  assert([channel isHidden] == ![keys containsObject:@"airplay"]);
  assert([renderer isHidden] == ![keys containsObject:@"dlna"]);
  for(NSMenuItem *choice in [channelMenu itemArray]){
    BOOL on=[keys containsObject:[choice representedObject]];
    assert(([choice state]==NSOnState)==on);
    assert([choice isEnabled]==(!on || [keys count]>1));
  }
  NSMutableArray *expanded=[NSMutableArray array];
  for(NSString *key in [self workerModes]){
    if([key isEqual:@"both"]){
      [expanded addObject:@"airplay"];
      [expanded addObject:@"dlna"];
    } else [expanded addObject:key];
  }
  assert([keys isEqual:expanded]);
}
- (void)exercise:(NSString *)expected select:(NSInteger)index {
  NSMenu *menu = [[[NSMenu alloc] initWithTitle:@"SnowAir"] autorelease];
  [menu setAutoenablesItems:NO];
  channel = [menu addItemWithTitle:@"AirPlay" action:NULL keyEquivalent:@""];
  renderer = [menu addItemWithTitle:@"DLNA" action:NULL keyEquivalent:@""];
  SASender *tx=[[[SASender alloc] init] autorelease];
  [tx->destinations addItemWithTitle:@"Вручную по IP"];
  [tx->kind selectItemAtIndex:1];
  NSArray *item=@[@0,@"192.168.50.2",@5002,@"Studio"];
  [tx found:item]; [tx found:item];
  assert([tx->destinations numberOfItems]==2);
  [tx->destinations selectItemAtIndex:1];[tx pick:nil];
  assert([[tx->host stringValue] isEqual:@"192.168.50.2"] && [tx->port intValue]==5002);
  [tx cancelSearch]; [tx found:@[@0,@"192.168.50.3",@5000,@"Late"]];
  assert([tx->destinations numberOfItems]==2);
  [tx->destinations selectItemAtIndex:0];[tx pick:nil];
  assert(![[tx->host stringValue] length] && [tx->port intValue]==5000);
  [self settings:nil];
  for(int k=1;k<=4;k++) {
    SnowMeter s={0}; s.kind=k; s.rate=48000; s.bits=16; s.samples=128;
    s.time=s.rx=s.pcm=1; s.peak[0]=1; s.peak[1]=0.5; s.power[0]=64;
    [monitor sample:s]; [panel display];
  }
  [panel orderOut:nil];
  assert([bufferSize intValue] == 350);
  [mode selectItemAtIndex:3];
  [self update:mode];
  assert([bufferSize intValue] == 1500);
  NSTask *probe = [[[NSTask alloc] init] autorelease];
  for (int ms = 100; ms <= 3000; ms += 50) {
    [bufferSize setIntValue:ms];
    [self update:bufferSize];
    NSDictionary *settings = [self values];
    assert([[settings objectForKey:@"bufferMs"] intValue] == ms);
    [self prepare:probe values:settings test:NO];
    assert([[[probe environment] objectForKey:@"SNOW_BUFFER"] intValue] == ms);
  }
  assert(![[probe environment] objectForKey:@"SNOW_FAST_UDP"]);
  NSDictionary *pins=[NSDictionary dictionaryWithObjectsAndKeys:
    @"missing-wifi",@"SNOW_IF_AIRPLAY",@"missing-lan",@"SNOW_IF_VBAN",nil];
  [self loadRoutes:pins];
  assert([[[self values] objectForKey:@"routes"] isEqual:pins]);
  [self prepare:probe values:[self values] test:NO];
  for(NSString *key in pins)
    assert([[[probe environment] objectForKey:key] isEqual:[pins objectForKey:key]]);
  assert(![[probe environment] objectForKey:@"SNOW_IF_DLNA"]);
  assert([[probe environment] objectForKey:@"SNOW_IPV4"]);
  [self loadRoutes:nil];
  assert(![[self selectedRoutes] count]);
  [fastUDP setState:NSOnState];
  [self prepare:probe values:[self values] test:NO];
  assert([[[probe environment] objectForKey:@"SNOW_FAST_UDP"] intValue]==1);
  [self prepare:probe values:[self values] test:YES];
  assert(![[probe environment] objectForKey:@"SNOW_FAST_UDP"]);
  assert([[[probe environment] objectForKey:@"SNOW_BUFFER"] intValue] == 150);
  [self addChannelMenu:menu];
  [self addLoginItem:menu];
  [self menuNeedsUpdate:menu];
  assert([loginItem state] == NSOffState);
  [menu performActionForItemAtIndex:[menu indexOfItem:loginItem]];
  assert(simulated == LoginOn && [loginItem state] == NSOnState);
  [menu performActionForItemAtIndex:[menu indexOfItem:loginItem]];
  assert(simulated == LoginOff && [loginItem state] == NSOffState);
  simulated = LoginApproval;
  [self menuNeedsUpdate:menu];
  assert([loginItem state] == NSMixedState);
  assert([channelMenu numberOfItems] == 4);
  [self checkSelection:expected];
  [channelMenu performActionForItemAtIndex:index];
  [self checkSelection:[[[NSProcessInfo processInfo] arguments] lastObject]];
}
@end
int main(int argc, char **argv) {
  NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
  [NSApplication sharedApplication];
  assert(argc == 4);
  MenuTest *test = [[MenuTest alloc] init];
  [test exercise:[NSString stringWithUTF8String:argv[1]] select:atoi(argv[2])];
  [test release];
  [pool drain];
  return 0;
}
