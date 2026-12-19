- (NSArray *)outputs {
 NSMutableArray *list=[NSMutableArray array];
 AudioObjectPropertyAddress a={kAudioHardwarePropertyDevices,kAudioObjectPropertyScopeGlobal,0};
 UInt32 size=0;
 if(AudioObjectGetPropertyDataSize(kAudioObjectSystemObject,&a,0,NULL,&size)) return list;
 AudioDeviceID *ids=malloc(size);
 if(ids && !AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,NULL,&size,ids)){
   for(UInt32 i=0;i<size/sizeof(*ids);i++){
     UInt32 n=0;
     AudioObjectPropertyAddress streams={kAudioDevicePropertyStreams,kAudioDevicePropertyScopeOutput,0};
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
 if(sender==bufferSize) [bufferSize setIntValue:(([bufferSize intValue]+5)/10)*10];
 BOOL live=[[self channels] isEqual:@"scream"] || [[self channels] isEqual:@"vban"];
 [delay setEnabled:!live && ![[self channels] isEqual:@"dlna"]];
 if(!live && [bufferSize intValue]<100) [bufferSize setIntValue:100];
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
- (void)clearLive:(id)sender {
 if(commands && [task isRunning]) {
   int fd=[[commands fileHandleForWriting] fileDescriptor];
   if(write(fd,"R",1)!=1) NSBeep();
 }
}
- (void)settings:(id)sender {
 if(!panel){
   panel=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,955,475) styleMask:NSTitledWindowMask|NSClosableWindowMask backing:NSBackingStoreBuffered defer:NO];
   [panel setReleasedWhenClosed:NO];[panel setTitle:@"SnowAir — Настройки"];[panel center];
   if(!monitor) monitor=[[Monitor alloc] initWithFrame:NSMakeRect(490,15,450,410)];
   [monitor setFrameSize:NSMakeSize(450,445)];
   [[panel contentView] addSubview:monitor];
   purge=[self control:[NSButton class] x:155 y:399 w:230];
   [purge setTitle:@"Сбросить буфер UDP"];
   [purge setTarget:self];[purge setAction:@selector(clearLive:)];
   [purge setBezelStyle:NSRoundedBezelStyle];
   NSArray *names=[NSArray arrayWithObjects:@"Имя приёмника",@"Порт AirPlay",@"Аудиовыход",@"Громкость",@"Задержка",@"Режим звука",@"Буфер",nil];
   for(int i=0;i<7;i++) [self label:[names objectAtIndex:i] x:10 y:356-40*i w:145];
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
   [mode addItemsWithTitles:[NSArray arrayWithObjects:@"Быстрый",@"Баланс",@"Качество",@"Стабильный",@"Минимальная задержка · UDP",nil]];
   [mode setTarget:self];[mode setAction:@selector(update:)];
   bufferSize=[self slider:120 low:10 high:3000];bufferText=[self label:@"" x:381 y:116 w:93];
   [bufferSize setNumberOfTickMarks:0];
   [bufferSize setToolTip:@"VBAN и Scream от 10 мс. AirPlay и DLNA от 100 мс. В AirPlay запас свыше 550 мс увеличивает задержку."];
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
 [purge setEnabled:commands!=nil];
 [alias setStringValue:[d objectForKey:@"name"]];[[alias cell] setPlaceholderString:ComputerName()];
 [port setIntValue:[[d objectForKey:@"port"] intValue]];
 [ipv4 setState:[[d objectForKey:@"ipv4"] boolValue]];
 [automatic setState:[[d objectForKey:@"auto"] boolValue]];
 [volume setIntValue:[[d objectForKey:@"volume"] intValue]];
 [delay setIntValue:[[d objectForKey:@"delay"] intValue]];
 BOOL live=[[self channels] isEqual:@"scream"] || [[self channels] isEqual:@"vban"];
 [mode setAutoenablesItems:NO];
 [[mode itemAtIndex:4] setEnabled:live];
 int profile=[[d objectForKey:@"mode"] intValue];
 [mode selectItemAtIndex:(!live && profile==4)?0:profile];
 int ms=[[d objectForKey:@"bufferMs"] intValue];
 [bufferSize setIntValue:ms>=10 && ms<=3000 ? ms : snow_preset((int)[mode indexOfSelectedItem])];
 [output removeAllItems];[output addItemWithTitle:@"Системный выход"];[[output lastItem] setRepresentedObject:@""];
 for(NSArray *pair in [self outputs]){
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
 return [NSDictionary dictionaryWithObjectsAndKeys:name,@"name",[NSNumber numberWithBool:[ipv4 state]],@"ipv4",[automatic state]?@"5000":[NSString stringWithFormat:@"%d",[p intValue]],@"port",[NSNumber numberWithBool:[automatic state]],@"auto",[NSNumber numberWithInt:[volume intValue]],@"volume",[NSNumber numberWithInt:[delay intValue]],@"delay",[NSNumber numberWithInt:[mode indexOfSelectedItem]],@"mode",[NSNumber numberWithInt:[bufferSize intValue]],@"bufferMs",[[output selectedItem] representedObject],@"uid",nil];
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
 [env setObject:[self channels] forKey:@"SNOW_CHANNELS"];
 [env setObject:uid forKey:@"SNOW_UPNP_UUID"];
 [env setObject:[name stringByAppendingString:@" · UPnP / DLNA"] forKey:@"SNOW_UPNP_NAME"];
 [env removeObjectForKey:@"SNOW_IPV4"];
 if([[d objectForKey:@"ipv4"] boolValue]) [env setObject:@"1" forKey:@"SNOW_IPV4"];
 [env removeObjectForKey:@"SNOW_MANUAL"];[env removeObjectForKey:@"SNOW_TEST"];
 if(![[d objectForKey:@"auto"] boolValue]) [env setObject:@"1" forKey:@"SNOW_MANUAL"];
 if(isTest) [env setObject:@"1" forKey:@"SNOW_TEST"];
 [env setObject:[d objectForKey:@"uid"] forKey:@"SNOW_UID"];
 [env setObject:[[d objectForKey:@"volume"] description] forKey:@"SNOW_VOLUME"];
 [env setObject:[[d objectForKey:@"delay"] description] forKey:@"SNOW_DELAY"];
 [env setObject:[[d objectForKey:@"mode"] description] forKey:@"SNOW_PROFILE"];
 int ms=[[d objectForKey:@"bufferMs"] intValue];
 if(ms<10||ms>3000) ms=snow_preset([[d objectForKey:@"mode"] intValue]);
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
 restart=task!=nil;
 [self toggle:nil];
}
