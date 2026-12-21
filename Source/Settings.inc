- (NSArray *)devicesForScope:(AudioObjectPropertyScope)scope {
 NSMutableArray *list=[NSMutableArray array];
 AudioObjectPropertyAddress a={kAudioHardwarePropertyDevices,kAudioObjectPropertyScopeGlobal,0};
 UInt32 size=0;
 if(AudioObjectGetPropertyDataSize(kAudioObjectSystemObject,&a,0,NULL,&size)) return list;
 AudioDeviceID *ids=malloc(size);
 if(ids && !AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,NULL,&size,ids)){
   for(UInt32 i=0;i<size/sizeof(*ids);i++){
     UInt32 n=0;
     AudioObjectPropertyAddress streams={kAudioDevicePropertyStreams,scope,0};
     if(AudioObjectGetPropertyDataSize(ids[i],&streams,0,NULL,&n)||!n) continue;
     CFStringRef uid=NULL,title=NULL;
     a.mSelector=kAudioDevicePropertyDeviceUID; n=sizeof(uid);
     if(AudioObjectGetPropertyData(ids[i],&a,0,NULL,&n,&uid)||!uid) continue;
     a.mSelector=kAudioObjectPropertyName; n=sizeof(title);
     if(!AudioObjectGetPropertyData(ids[i],&a,0,NULL,&n,&title)&&title){
       [list addObject:[NSArray arrayWithObjects:(NSString*)title,(NSString*)uid,nil]];
       CFRelease(title);
     }
     CFRelease(uid);
   }
 }
 free(ids);
 return list;
}
- (id)control:(Class)cls x:(int)x y:(int)y w:(int)w {
 NSControl *c=[[[cls alloc] initWithFrame:NSMakeRect(x,y,w,26)] autorelease];
 [[panel contentView] addSubview:c];
 return c;
}
- (NSTextField *)label:(NSString*)title x:(int)x y:(int)y w:(int)w {
 NSTextField *c=[self control:[NSTextField class] x:x y:y w:w];
 [c setEditable:NO];[c setBordered:NO];[c setDrawsBackground:NO];
 [c setStringValue:title];[c setAlignment:NSRightTextAlignment];
 return c;
}
- (NSButton *)action:(NSString*)title x:(int)x w:(int)w sel:(SEL)sel {
 NSButton *b=[self control:[NSButton class] x:x y:18 w:w];
 [b setTitle:title];[b setBezelStyle:NSRoundedBezelStyle];[b setTarget:self];[b setAction:sel];
 return b;
}
- (void)update:(id)sender {
 if(sender==mode) [bufferSize setIntValue:snow_preset((int)[mode indexOfSelectedItem])];
 [bufferText setStringValue:[NSString stringWithFormat:@"%d мс",[bufferSize intValue]]];
 [port setEnabled:![automatic state]];
 [volumeText setStringValue:[NSString stringWithFormat:@"%d %%",[volume intValue]]];
 [delayText setStringValue:[NSString stringWithFormat:@"%+d мс",[delay intValue]]];
}
- (NSSlider *)slider:(int)y low:(int)lo high:(int)hi {
 NSSlider *s=[self control:[NSSlider class] x:166 y:y w:215];
 [s setMinValue:lo];[s setMaxValue:hi];[s setContinuous:YES];[s setTarget:self];[s setAction:@selector(update:)];
 return s;
}
- (void)loadRoutes:(NSDictionary *)saved {
 NSMutableDictionary *names=[NSMutableDictionary dictionary];
 CFArrayRef adapters=SCNetworkInterfaceCopyAll();
 for(id adapter in (NSArray *)adapters){
   NSString *name=(NSString *)SCNetworkInterfaceGetBSDName((SCNetworkInterfaceRef)adapter);
   NSString *label=(NSString *)SCNetworkInterfaceGetLocalizedDisplayName((SCNetworkInterfaceRef)adapter);
   if(name && label) [names setObject:label forKey:name];
 }
 if(adapters) CFRelease(adapters);
 NSMutableDictionary *options=[NSMutableDictionary dictionary];
 struct ifaddrs *list=NULL;
 if(!getifaddrs(&list)){
   for(struct ifaddrs *i=list;i;i=i->ifa_next){
     if(!i->ifa_addr || i->ifa_addr->sa_family!=AF_INET || !(i->ifa_flags&IFF_UP) ||
         (i->ifa_flags&(IFF_LOOPBACK|IFF_POINTOPOINT))) continue;
     NSString *name=[NSString stringWithUTF8String:i->ifa_name];
     char ip[INET_ADDRSTRLEN];
     if([options objectForKey:name] || !inet_ntop(AF_INET,&((struct sockaddr_in *)i->ifa_addr)->sin_addr,ip,sizeof ip)) continue;
     NSString *label=[names objectForKey:name];
     [options setObject:[NSString stringWithFormat:@"%@%@ · %s",label?[label stringByAppendingString:@" · "]:@"",name,ip] forKey:name];
   }
   freeifaddrs(list);
 }
 for(int k=0;k<4;k++){
   NSPopUpButton *popup=routes[k];
   [popup removeAllItems];
   [popup addItemWithTitle:@"Автоматически · все интерфейсы"];
   [[popup lastItem] setRepresentedObject:@""];
   NSString *wanted=[saved objectForKey:[NSString stringWithUTF8String:routeKeys[k]]];
   for(NSString *name in [[options allKeys] sortedArrayUsingSelector:@selector(compare:)]){
     [popup addItemWithTitle:[options objectForKey:name]];
     [[popup lastItem] setRepresentedObject:name];
   }
   if([wanted length] && ![options objectForKey:wanted]){
     [popup addItemWithTitle:[wanted stringByAppendingString:@" · недоступен"]];
     [[popup lastItem] setRepresentedObject:wanted];
   }
   [popup selectItemAtIndex:[wanted length]?[popup indexOfItemWithRepresentedObject:wanted]:0];
 }
}
- (NSDictionary *)selectedRoutes {
 NSMutableDictionary *selection=[NSMutableDictionary dictionary];
 for(int k=0;k<4;k++){
   NSString *value=[[routes[k] selectedItem] representedObject];
   if([value length]) [selection setObject:value forKey:[NSString stringWithUTF8String:routeKeys[k]]];
 }
 return selection;
}
- (void)settings:(id)sender {
 if(!panel){
   panel=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,955,645) styleMask:NSTitledWindowMask|NSClosableWindowMask backing:NSBackingStoreBuffered defer:NO];
   [panel setReleasedWhenClosed:NO];[panel setTitle:@"SnowAir — Настройки"];[panel center];
   if(!monitor) monitor=[[Monitor alloc] initWithFrame:NSMakeRect(490,15,450,532)];
   [[panel contentView] addSubview:monitor];
   NSArray *names=[NSArray arrayWithObjects:@"Имя приёмника",@"Порт AirPlay",@"Аудиовыход",@"Громкость",@"Задержка",@"Режим звука",@"Буфер",nil];
   for(int i=0;i<7;i++) [self label:[names objectAtIndex:i] x:10 y:356-40*i w:145];
   NSArray *protocols=[NSArray arrayWithObjects:@"AirPlay",@"UPnP / DLNA",@"VBAN",@"Scream",nil];
   for(int k=0;k<4;k++){
     int x=(k%2)*470,y=601-36*(k/2);
     [self label:[protocols objectAtIndex:k] x:x+8 y:y-4 w:109];
     routes[k]=[self control:[NSPopUpButton class] x:x+124 y:y w:340];
     [routes[k] setToolTip:@"Сетевой интерфейс для этого канала. Ручной выбор использует IPv4 без перехода на другую сеть."];
   }
   fastUDP=[self control:[NSButton class] x:44 y:418 w:420];
   [fastUDP setButtonType:NSSwitchButton];
   [fastUDP setTitle:@"Минимальная задержка VBAN и Scream · 24 мс"];
   [fastUDP setToolTip:@"Стартовый буфер 24 мс вместо общего буфера. При перегрузке старый звук пропускается. Для возврата к 0.7.0 снимите галочку."];
   alias=[self control:[NSTextField class] x:166 y:360 w:300];
   [alias setToolTip:@"Оставьте пустым для имени компьютера. Длинные имена сокращаются, чтобы поместилась подпись канала."];
   port=[self control:[NSTextField class] x:166 y:320 w:92];
   automatic=[self control:[NSButton class] x:272 y:320 w:190];
   [automatic setButtonType:NSSwitchButton];[automatic setTitle:@"Автоматически"];
   [automatic setTarget:self];[automatic setAction:@selector(update:)];
   output=[self control:[NSPopUpButton class] x:163 y:280 w:306];
   volume=[self slider:240 low:0 high:100];volumeText=[self label:@"" x:381 y:236 w:85];
   delay=[self slider:200 low:-500 high:500];delayText=[self label:@"" x:381 y:196 w:85];
   [delay setToolTip:@"Поправка к задержке AirPlay от −500 до +500 мс. Положительные значения откладывают звук."];
   [alias setToolTip:@"Оставьте пустым для системного имени компьютера."];
   [delay setNumberOfTickMarks:41];[delay setAllowsTickMarkValuesOnly:YES];
   mode=[self control:[NSPopUpButton class] x:163 y:160 w:306];
   [mode setToolTip:@"Режим задаёт начальный размер буфера и качество преобразования AirPlay. Буфер можно изменить отдельно."];
   [mode addItemsWithTitles:[NSArray arrayWithObjects:@"Быстрый",@"Баланс",@"Качество",@"Стабильный",nil]];
   [mode setTarget:self];[mode setAction:@selector(update:)];
   bufferSize=[self slider:120 low:100 high:3000];bufferText=[self label:@"" x:381 y:116 w:93];
   [bufferSize setNumberOfTickMarks:59];[bufferSize setAllowsTickMarkValuesOnly:YES];
   [bufferSize setToolTip:@"Общий запас для AirPlay и DLNA. В AirPlay всё свыше 550 мс увеличивает задержку."];
   ipv4=[self control:[NSButton class] x:166 y:89 w:280];
   [ipv4 setButtonType:NSSwitchButton];[ipv4 setTitle:@"Только IPv4"];
   [ipv4 setToolTip:@"Отключает IPv6 для AirPlay. Для UPnP всегда используется IPv4."];
   NSTextField *tip=[self label:@"Применение прервёт текущую передачу звука." x:20 y:65 w:450];
   [tip setTextColor:[NSColor darkGrayColor]];[tip setAlignment:NSCenterTextAlignment];
   testButton=[self action:@"Тест звука" x:16 w:130 sel:@selector(test:)];
   [self action:@"Отмена" x:225 w:110 sel:@selector(cancel:)];
   [[self action:@"Применить" x:338 w:135 sel:@selector(apply:)] setKeyEquivalent:@"\r"];
 }
 NSDictionary *d=[self saved];
 [self loadRoutes:[d objectForKey:@"routes"]];
 [alias setStringValue:[d objectForKey:@"name"]];[[alias cell] setPlaceholderString:ComputerName()];
 [port setIntValue:[[d objectForKey:@"port"] intValue]];
 [fastUDP setState:[[d objectForKey:@"fastUDP"] boolValue]];
 [ipv4 setState:[[d objectForKey:@"ipv4"] boolValue]];
 [automatic setState:[[d objectForKey:@"auto"] boolValue]];
 [volume setIntValue:[[d objectForKey:@"volume"] intValue]];
 [delay setIntValue:[[d objectForKey:@"delay"] intValue]];
 [mode selectItemAtIndex:[[d objectForKey:@"mode"] intValue]];
 int ms=[[d objectForKey:@"bufferMs"] intValue];
 [bufferSize setIntValue:ms>=100 && ms<=3000 ? ms : snow_preset((int)[mode indexOfSelectedItem])];
 [output removeAllItems];[output addItemWithTitle:@"Системный выход"];[[output lastItem] setRepresentedObject:@""];
 for(NSArray *pair in [self devicesForScope:kAudioDevicePropertyScopeOutput]){
   NSMenuItem *m=[[[NSMenuItem alloc] initWithTitle:[pair objectAtIndex:0] action:NULL keyEquivalent:@""] autorelease];
   [m setRepresentedObject:[pair objectAtIndex:1]];[[output menu] addItem:m];
   if([[m representedObject] isEqual:[d objectForKey:@"uid"]]) [output selectItem:m];
 }
 [self update:nil];[NSApp activateIgnoringOtherApps:YES];[panel makeKeyAndOrderFront:nil];
}
- (NSDictionary*)saved {
 NSDictionary *d=[[NSUserDefaults standardUserDefaults] dictionaryForKey:@"SnowSettings"];
 if(d) return d;
 return [NSDictionary dictionaryWithObjectsAndKeys:@"",@"name",@"5000",@"port",@"1",@"auto",@"100",@"volume",@"0",@"delay",@"1",@"mode",@"",@"uid",nil];
}
- (NSDictionary*)values {
 NSString *name=[[alias stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
 NSString *p=[port stringValue];
 if([name lengthOfBytesUsingEncoding:NSUTF8StringEncoding]>50 || (![automatic state] && ([p intValue]<1024 || [p intValue]>65535 || [p rangeOfCharacterFromSet:[[NSCharacterSet decimalDigitCharacterSet] invertedSet]].location!=NSNotFound))){
   NSRunAlertPanel(@"SnowAir",@"Имя до 50 байт UTF-8. Порт от 1024 до 65535.",@"OK",nil,nil);return nil;
 }
 return [NSDictionary dictionaryWithObjectsAndKeys:name,@"name",[self selectedRoutes],@"routes",[NSNumber numberWithBool:[fastUDP state]],@"fastUDP",[NSNumber numberWithBool:[ipv4 state]],@"ipv4",[automatic state]?@"5000":[NSString stringWithFormat:@"%d",[p intValue]],@"port",[NSNumber numberWithBool:[automatic state]],@"auto",[NSNumber numberWithInt:[volume intValue]],@"volume",[NSNumber numberWithInt:[delay intValue]],@"delay",[NSNumber numberWithInt:[mode indexOfSelectedItem]],@"mode",[NSNumber numberWithInt:[bufferSize intValue]],@"bufferMs",[[output selectedItem] representedObject],@"uid",nil];
}
- (void)prepare:(NSTask*)t values:(NSDictionary*)d test:(BOOL)isTest {
 [t setLaunchPath:[[NSBundle mainBundle] executablePath]];
 NSString *name=[d objectForKey:@"name"];if(![name length]) name=ComputerName();
 // Keep the suffix intact within the 50-byte RAOP name limit.
 while([name lengthOfBytesUsingEncoding:NSUTF8StringEncoding]>39)
   name=[name substringToIndex:[name rangeOfComposedCharacterSequenceAtIndex:[name length]-1].location];
 if(![name length])name=@"SnowAir";
 if(!isTest) [heading setTitle:name];
 NSMutableDictionary *env=[NSMutableDictionary dictionaryWithDictionary:[[NSProcessInfo processInfo] environment]];
 NSUserDefaults *prefs=[NSUserDefaults standardUserDefaults];
 NSString *uid=[prefs stringForKey:@"RendererUUID"];
 if(!uid){
   CFUUIDRef ident=CFUUIDCreate(NULL);
   uid=[(NSString *)CFUUIDCreateString(NULL,ident) autorelease];
   CFRelease(ident);
   [prefs setObject:uid forKey:@"RendererUUID"];
 }
 [env setObject:[[self workerModes] objectAtIndex:0] forKey:@"SNOW_CHANNELS"];
 [env removeObjectForKey:@"SNOW_FAST_UDP"];
 if(!isTest && [[d objectForKey:@"fastUDP"] boolValue]) [env setObject:@"1" forKey:@"SNOW_FAST_UDP"];
 [env setObject:uid forKey:@"SNOW_UPNP_UUID"];
 [env setObject:[name stringByAppendingString:@" · UPnP / DLNA"] forKey:@"SNOW_UPNP_NAME"];
 for(int k=0;k<4;k++){
   NSString *key=[NSString stringWithUTF8String:routeKeys[k]];
   [env removeObjectForKey:key];
   NSString *name=[[d objectForKey:@"routes"] objectForKey:key];
   if(!isTest && [name length]) [env setObject:name forKey:key];
 }
 [env removeObjectForKey:@"SNOW_IPV4"];
 if([env objectForKey:@"SNOW_IF_AIRPLAY"] || [[d objectForKey:@"ipv4"] boolValue]) [env setObject:@"1" forKey:@"SNOW_IPV4"];
 [env removeObjectForKey:@"SNOW_MANUAL"];[env removeObjectForKey:@"SNOW_TEST"];
 if(![[d objectForKey:@"auto"] boolValue]) [env setObject:@"1" forKey:@"SNOW_MANUAL"];
 if(isTest) [env setObject:@"1" forKey:@"SNOW_TEST"];
 [env setObject:[d objectForKey:@"uid"] forKey:@"SNOW_UID"];
 [env setObject:[[d objectForKey:@"volume"] description] forKey:@"SNOW_VOLUME"];
 [env setObject:[[d objectForKey:@"delay"] description] forKey:@"SNOW_DELAY"];
 [env setObject:[[d objectForKey:@"mode"] description] forKey:@"SNOW_PROFILE"];
 int ms=[[d objectForKey:@"bufferMs"] intValue];
 if(ms<100||ms>3000) ms=snow_preset([[d objectForKey:@"mode"] intValue]);
 [env setObject:[NSString stringWithFormat:@"%d",isTest ? 150 : ms] forKey:@"SNOW_BUFFER"];
 [t setEnvironment:env];
 [t setArguments:[NSArray arrayWithObjects:@"--snow-receiver",@"-a",[name stringByAppendingString:@" · AirPlay"],@"-p",[[d objectForKey:@"port"] description],@"-v",nil]];
}
- (void)test:(id)sender {
 NSDictionary *d=[self values];if(!d||tester) return;
 tester=[[NSTask alloc] init];[self prepare:tester values:d test:YES];
 [testButton setEnabled:NO];
 @try { [tester launch]; }
 @catch(NSException *e){[tester release];tester=nil;[testButton setEnabled:YES];NSRunAlertPanel(@"SnowAir",@"%@",@"OK",nil,nil,[e reason]);}
}
- (void)cancel:(id)sender {[panel orderOut:nil];}
- (void)apply:(id)sender {
 NSDictionary *d=[self values];if(!d)return;
 [[NSUserDefaults standardUserDefaults] setObject:d forKey:@"SnowSettings"];
 [[NSUserDefaults standardUserDefaults] synchronize];[panel orderOut:nil];
 restart=workers!=nil;
 [self toggle:nil];
}
