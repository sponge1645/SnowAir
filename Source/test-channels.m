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
  assert([[self channels] isEqualToString:expected]);
  assert([channel isHidden] == (![expected isEqual:@"both"] && ![expected isEqual:@"airplay"]));
  assert([renderer isHidden] == [expected isEqualToString:@"airplay"]);
  NSInteger checks = 0;
  for (NSMenuItem *choice in [channelMenu itemArray]) {
    if ([choice state] == NSOnState) {
      assert([[choice representedObject] isEqual:expected]);
      checks++;
    }
  }
  assert(checks == 1);
  NSTask *worker = [[[NSTask alloc] init] autorelease];
  [self prepare:worker values:[self saved] test:NO];
  assert([[[worker environment] objectForKey:@"SNOW_CHANNELS"] isEqual:expected]);
}
- (void)exercise:(NSString *)expected select:(NSInteger)index {
  NSMenu *menu = [[[NSMenu alloc] initWithTitle:@"SnowAir"] autorelease];
  [menu setAutoenablesItems:NO];
  channel = [menu addItemWithTitle:@"AirPlay" action:NULL keyEquivalent:@""];
  renderer = [menu addItemWithTitle:@"DLNA" action:NULL keyEquivalent:@""];
  [self settings:nil];
  for(int k=1;k<=4;k++) {
    SnowMeter s={0}; s.kind=k; s.rate=48000; s.bits=16; s.samples=128;
    s.time=s.rx=s.pcm=1; s.peak[0]=1; s.peak[1]=0.5; s.power[0]=64;
    [monitor sample:s]; [panel display];
  }
  [panel orderOut:nil];
  assert([bufferSize intValue] == 350);
  if([expected isEqual:@"scream"] || [expected isEqual:@"vban"]) {
    [mode selectItemAtIndex:4];
    [self update:mode];
    assert([bufferSize intValue]==30);
    [bufferSize setIntValue:10];
    [self update:bufferSize];
    assert([bufferSize intValue]==10);
  }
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
  [self prepare:probe values:[self values] test:YES];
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
  assert([channelMenu numberOfItems] == 5);
  [self checkSelection:expected];
  [channelMenu performActionForItemAtIndex:index];
  [self checkSelection:[[channelMenu itemAtIndex:index] representedObject]];
}
@end
int main(int argc, char **argv) {
  NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
  [NSApplication sharedApplication];
  assert(argc == 3);
  MenuTest *test = [[MenuTest alloc] init];
  [test exercise:[NSString stringWithUTF8String:argv[1]] select:atoi(argv[2])];
  [test release];
  [pool drain];
  return 0;
}
