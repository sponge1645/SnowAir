// Run only on a clean macOS CI runner. Exercise the real Cocoa menu and
// preferences in consecutive launches without advertising on the runner LAN.
#define main snow_application_main
#include "SnowAir.m"
#undef main
#include <assert.h>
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
  assert([channel isHidden] == [expected isEqualToString:@"dlna"]);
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
  assert([channelMenu numberOfItems] == 3);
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
