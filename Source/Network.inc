// Browse only the AirPlay audio service. A discovery does not prove UDP reachability.
- (void)stopBrowse {
 [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(browseTimeout) object:nil];
 [browser setDelegate:nil]; [browser stop]; [browser release]; browser=nil;
}
- (void)networkResult:(NSString *)message {
 BOOL show=showNetwork;
 [self stopBrowse];
 if(show){
   [NSApp activateIgnoringOtherApps:YES];
   NSRunAlertPanel(@"SnowAir — Локальная сеть",@"%@",@"OK",nil,nil,message);
 }
}
- (void)browseTimeout {
 [self networkResult:@"За 15 секунд службы AirPlay не найдены. Это не доказывает отказ в доступе. Проверьте локальную сеть в настройках конфиденциальности macOS."];
}
- (void)checkNetwork:(id)sender {
 [self stopBrowse];
 showNetwork=sender!=nil;
 if(showNetwork) [NSApp activateIgnoringOtherApps:YES];
 browser=[[NSNetServiceBrowser alloc] init];
 [browser setDelegate:self];
 [self performSelector:@selector(browseTimeout) withObject:nil afterDelay:15];
 [browser searchForServicesOfType:@"_raop._tcp." inDomain:@"local."];
}
- (void)netServiceBrowser:(NSNetServiceBrowser*)b didFindService:(NSNetService*)service moreComing:(BOOL)more {
 if(b==browser) [self networkResult:@"Bonjour видит службу AirPlay. Это может быть сам SnowAir. Подключите отправитель заново. Проверка обмена UDP выполняется во время передачи музыки."];
}
- (void)netServiceBrowser:(NSNetServiceBrowser*)b didNotSearch:(NSDictionary*)error {
 if(b==browser) [self networkResult:[NSString stringWithFormat:@"Ошибка Bonjour (%@). Проверьте доступ SnowAir в разделе «Конфиденциальность и безопасность → Локальная сеть».",[error objectForKey:NSNetServicesErrorCode]]];
}
