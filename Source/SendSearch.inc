// All UI updates run on the main thread. A generation excludes old scan results.
static BOOL sa_private(struct in_addr ip){
 unsigned v=ntohl(ip.s_addr);
 return v>>24==10 || v>>20==0xac1 || v>>16==0xc0a8 || v>>16==0xa9fe;
}
static BOOL sa_remote(struct in_addr ip){
 if(!sa_private(ip))return NO;
 struct ifaddrs *all=NULL;if(getifaddrs(&all))return NO;
 BOOL local=NO,onLink=NO;
 for(struct ifaddrs *i=all;i;i=i->ifa_next){
  if(!i->ifa_addr||i->ifa_addr->sa_family!=AF_INET||!(i->ifa_flags&IFF_UP))continue;
  unsigned a=((struct sockaddr_in*)i->ifa_addr)->sin_addr.s_addr;
  if(a==ip.s_addr)local=YES;
  if(i->ifa_netmask && !(i->ifa_flags&IFF_POINTOPOINT)){
   unsigned mask=((struct sockaddr_in*)i->ifa_netmask)->sin_addr.s_addr;
   if(mask && !((a^ip.s_addr)&mask))onLink=YES;
  }
 }
 freeifaddrs(all);return onLink && !local;
}
static NSString *sa_field(const unsigned char *s,int limit){
 int n=0;while(n<limit && s[n]>=32)n++;
 return [[[NSString alloc] initWithBytes:s length:n encoding:NSUTF8StringEncoding] autorelease];
}
static void sa_probe(int fd,int mode){
 struct ifaddrs *all=NULL;if(getifaddrs(&all))return;
 int one=1;setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&one,sizeof one);
 unsigned char ttl=1;setsockopt(fd,IPPROTO_IP,IP_MULTICAST_TTL,&ttl,sizeof ttl);
 for(struct ifaddrs *i=all;i;i=i->ifa_next){
  if(!i->ifa_addr||i->ifa_addr->sa_family!=AF_INET||!(i->ifa_flags&IFF_UP)||
     !(i->ifa_flags&IFF_MULTICAST)||(i->ifa_flags&(IFF_LOOPBACK|IFF_POINTOPOINT)))continue;
  struct in_addr addr=((struct sockaddr_in*)i->ifa_addr)->sin_addr;
  if(!sa_private(addr)||setsockopt(fd,IPPROTO_IP,IP_MULTICAST_IF,&addr,sizeof addr))continue;
  struct sockaddr_in to={0};to.sin_family=AF_INET;
  if(mode==2){
   const char *msg="M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";
   to.sin_addr.s_addr=inet_addr("239.255.255.250");to.sin_port=htons(1900);
   sendto(fd,msg,strlen(msg),0,(struct sockaddr*)&to,sizeof to);
  }else{
   unsigned char ping[704]={0};memcpy(ping,"VBAN",4);ping[4]=0x60;
   memcpy(ping+8,"Ping",4);memcpy(ping+192,"SnowAir",7);
   if((i->ifa_flags&IFF_BROADCAST) && i->ifa_broadaddr){
    to.sin_addr=((struct sockaddr_in*)i->ifa_broadaddr)->sin_addr;to.sin_port=htons(6980);
    sendto(fd,ping,sizeof ping,0,(struct sockaddr*)&to,sizeof to);
   }
   // SnowAir receivers bound to a specific unicast address use a side socket.
   to.sin_addr.s_addr=inet_addr("239.255.69.80");to.sin_port=htons(46980);
   sendto(fd,ping,sizeof ping,0,(struct sockaddr*)&to,sizeof to);
  }
 }
 freeifaddrs(all);
}
@interface SASender (Discovery) <NSNetServiceBrowserDelegate,NSNetServiceDelegate>
-(void)search:(id)sender;
-(void)cancelSearch;
@end
@implementation SASender (Discovery)
-(void)cancelSearch{
 generation++;
 [finder setDelegate:nil];[finder stop];[finder release];finder=nil;
 for(NSNetService *service in resolving){[service setDelegate:nil];[service stop];}
 [resolving removeAllObjects];
 [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(scanFinished) object:nil];
}
-(void)scanFinished{
 if(running)return;
 [refresh setEnabled:YES];
 int n=(int)[destinations numberOfItems]-1;
 [status setStringValue:n?[NSString stringWithFormat:@"Найдено устройств: %d. Выберите приёмник.",n]:@"Нет ответов. Проверьте сеть или введите IPv4 вручную."];
}
-(void)search:(id)sender{
 if(running)return;
 [self cancelSearch];
 if([[destinations selectedItem] representedObject])[host setStringValue:@""];
 [destinations removeAllItems];[destinations addItemWithTitle:@"Вручную по IP"];
 [refresh setEnabled:NO];[status setStringValue:@"Поиск в локальной сети…"];
 int mode=(int)[kind indexOfSelectedItem];
 if(mode==1){
  finder=[[NSNetServiceBrowser alloc] init];[finder setDelegate:self];
  [finder searchForServicesOfType:@"_raop._tcp." inDomain:@"local."];
  [self performSelector:@selector(scanFinished) withObject:nil afterDelay:4];
 }else{
  [NSThread detachNewThreadSelector:@selector(scanUDP:) toTarget:self withObject:
   [NSArray arrayWithObjects:[NSNumber numberWithInt:generation],[NSNumber numberWithInt:mode],nil]];
 }
}
-(void)pick:(id)sender{
 NSArray *a=[[destinations selectedItem] representedObject];
 [host setStringValue:a?[a objectAtIndex:1]:@""];
 if([kind indexOfSelectedItem]!=2)[port setIntValue:a?[[a objectAtIndex:2] intValue]:([kind indexOfSelectedItem]?5000:6980)];
}
-(void)controlTextDidChange:(NSNotification*)note{
 if([note object]==host||[note object]==port)[destinations selectItemAtIndex:0];
}
-(void)found:(NSArray*)a{
 if([[a objectAtIndex:0] intValue]!=generation||running)return;
 if([a count]==1){[self scanFinished];return;}
 NSString *ip=[a objectAtIndex:1],*name=[a objectAtIndex:3];
 NSNumber *p=[a objectAtIndex:2];
 if([p intValue]<1||[p intValue]>65535)return;
 for(NSMenuItem *entry in [destinations itemArray]){
  NSArray *old=[entry representedObject];
  if([[old objectAtIndex:1] isEqual:ip] && [[old objectAtIndex:2] isEqual:p])return;
 }
 NSString *title=[NSString stringWithFormat:@"%@ · %@",[name length]?name:@"Приёмник",ip];
 if([kind indexOfSelectedItem]!=2)title=[title stringByAppendingFormat:@":%@",p];
 [destinations addItemWithTitle:title];[[destinations lastItem] setRepresentedObject:a];
 if([refresh isEnabled])[self scanFinished];
}
-(void)netServiceBrowser:(NSNetServiceBrowser*)browser didFindService:(NSNetService*)service moreComing:(BOOL)more{
 if(browser!=finder)return;
 [resolving addObject:service];[service setDelegate:self];[service resolveWithTimeout:4];
}
-(void)netServiceDidResolveAddress:(NSNetService*)service{
 if(![resolving containsObject:service])return;
 NSString *name=[service name];NSRange sep=[name rangeOfString:@"@"];
 if(sep.location==12)name=[name substringFromIndex:13];
 for(NSData *d in [service addresses]){
  if([d length]<sizeof(struct sockaddr_in))continue;
  const struct sockaddr_in *a=[d bytes];
  if(a->sin_family!=AF_INET||!sa_remote(a->sin_addr))continue;
  char buf[32];inet_ntop(AF_INET,&a->sin_addr,buf,sizeof buf);
  [self found:[NSArray arrayWithObjects:[NSNumber numberWithInt:generation],[NSString stringWithUTF8String:buf],[NSNumber numberWithInt:ntohs(a->sin_port)],name,nil]];
 }
}
-(void)scanUDP:(NSArray*)args{
 NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
 NSNumber *token=[args objectAtIndex:0];int mode=[[args objectAtIndex:1] intValue];
 int fd=sa_socket(SOCK_DGRAM);
 if(fd>=0){
  NSMutableSet *seen=[NSMutableSet set];
  for(int pass=0;pass<2;pass++){
   sa_probe(fd,mode);
   NSDate *limit=[NSDate dateWithTimeIntervalSinceNow:1.4];
   while([limit timeIntervalSinceNow]>0 && [seen count]<64){
    struct pollfd poller={fd,POLLIN,0};if(poll(&poller,1,100)<=0)continue;
    struct sockaddr_in peer;socklen_t size=sizeof peer;unsigned char b[4096];
    int n=recvfrom(fd,b,sizeof b-1,0,(struct sockaddr*)&peer,&size);
    if(n<28||!sa_remote(peer.sin_addr))continue;
    char buf[32];inet_ntop(AF_INET,&peer.sin_addr,buf,sizeof buf);
    NSString *ip=[NSString stringWithUTF8String:buf];if([seen containsObject:ip])continue;
    NSString *name=nil;int p=6980;
    if(mode==0){
     if(n<28||memcmp(b,"VBAN",4)||(b[4]&224)!=96||b[5]!=128||b[6]!=0)continue;
     if(n>=256)name=sa_field(b+192,64);
     if(![name length]&&n>=448)name=sa_field(b+384,64);
     if(![name length])name=@"VBAN";
    }else{
     b[n]=0;
     if(strncasecmp((char*)b,"HTTP/1.1 200",12))continue;
     NSString *reply=[[[NSString alloc] initWithBytes:b length:n encoding:NSISOLatin1StringEncoding] autorelease];
     if([reply rangeOfString:@":device:MediaRenderer:" options:NSCaseInsensitiveSearch].location==NSNotFound)continue;
     name=@"DLNA";p=1900;
     for(NSString *line in [reply componentsSeparatedByString:@"\r\n"]){
      if([[line lowercaseString] hasPrefix:@"server:"] && [line length]>8){
       name=[line substringWithRange:NSMakeRange(8,MIN((NSUInteger)32,[line length]-8))];break;
      }
     }
    }
    [seen addObject:ip];
    [self performSelectorOnMainThread:@selector(found:) withObject:[NSArray arrayWithObjects:token,ip,[NSNumber numberWithInt:p],name,nil] waitUntilDone:NO];
   }
  }
  close(fd);
 }
 [self performSelectorOnMainThread:@selector(found:) withObject:[NSArray arrayWithObject:token] waitUntilDone:NO];
 [pool drain];
}
@end
