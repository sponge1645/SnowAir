// Read the account's login items each time the menu opens. There is no
// parallel preference that can drift from changes made in System Settings.
#ifdef SNOW_MODERN
#import <ServiceManagement/ServiceManagement.h>
#else
#import <CoreServices/CoreServices.h>
#endif

typedef enum { LoginOff, LoginOn, LoginApproval, LoginUnavailable } LoginState;

#ifdef SNOW_MODERN
static LoginState LoginStatus(void) {
  switch ([[SMAppService mainAppService] status]) {
    case SMAppServiceStatusNotRegistered: return LoginOff;
    case SMAppServiceStatusEnabled: return LoginOn;
    case SMAppServiceStatusRequiresApproval: return LoginApproval;
    default: return LoginUnavailable;
  }
}

static BOOL SetLoginEnabled(BOOL enabled, NSError **error) {
  SMAppService *service = [SMAppService mainAppService];
  return enabled ? [service registerAndReturnError:error]
                 : [service unregisterAndReturnError:error];
}
#else
// Session login items are available on 10.6. Match this app's resolved
// path only. Never mount another volume or remove another copy by name.
static LoginState SessionLoginItem(BOOL change, BOOL enabled) {
  LSSharedFileListRef list = LSSharedFileListCreate(NULL, kLSSharedFileListSessionLoginItems, NULL);
  if (!list) return LoginUnavailable;
  UInt32 seed = 0;
  CFArrayRef items = LSSharedFileListCopySnapshot(list, &seed);
  if (!items) {
    CFRelease(list);
    return LoginUnavailable;
  }
  NSString *path = [[[NSBundle mainBundle] bundlePath] stringByResolvingSymlinksInPath];
  LoginState state = LoginOff;
  for (CFIndex i = 0; i < CFArrayGetCount(items); i++) {
    LSSharedFileListItemRef entry = (LSSharedFileListItemRef)CFArrayGetValueAtIndex(items, i);
    CFURLRef url = NULL;
    OSStatus rc = LSSharedFileListItemResolve(entry, kLSSharedFileListNoUserInteraction |
       kLSSharedFileListDoNotMountVolumes, &url, NULL);
    if (rc != noErr || !url) continue;
    BOOL matches = [[[(NSURL *)url path] stringByResolvingSymlinksInPath] isEqualToString:path];
    CFRelease(url);
    if (!matches) continue;
    if (!change || enabled) {
      state = LoginOn;
      break;
    }
    if (LSSharedFileListItemRemove(list, entry) != noErr) state = LoginUnavailable;
  }
  if (change && enabled && state == LoginOff) {
    NSURL *url = [NSURL fileURLWithPath:path isDirectory:YES];
    LSSharedFileListItemRef added = LSSharedFileListInsertItemURL(list, kLSSharedFileListItemLast,
        NULL, NULL, (CFURLRef)url, NULL, NULL);
    state = added ? LoginOn : LoginUnavailable;
    if (added) CFRelease(added);
  }
  CFRelease(items);
  CFRelease(list);
  return state;
}
static LoginState LoginStatus(void) { return SessionLoginItem(NO, NO); }
static BOOL SetLoginEnabled(BOOL enabled, NSError **error) {
  return SessionLoginItem(YES, enabled) == (enabled ? LoginOn : LoginOff);
}
#endif
