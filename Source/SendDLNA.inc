#import <curl/curl.h>
static size_t sa_collect(char *p,size_t size,size_t n,void *ctx){
 NSMutableData *d=(NSMutableData *)ctx;
 if([d length]+size*n>512*1024)return 0;
 [d appendBytes:p length:size*n];return size*n;
}
static NSData *sa_http(NSURL *url,NSString *action,NSString *args){
 CURL *c=curl_easy_init();if(!c)return nil;
 NSMutableData *data=[NSMutableData data];struct curl_slist *hs=NULL;
 curl_easy_setopt(c,CURLOPT_URL,[[url absoluteString] UTF8String]);
 curl_easy_setopt(c,CURLOPT_PROXY,"");
 curl_easy_setopt(c,CURLOPT_TIMEOUT,5L);
 curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L);
 curl_easy_setopt(c,CURLOPT_FAILONERROR,1L);
 curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,sa_collect);
 curl_easy_setopt(c,CURLOPT_WRITEDATA,data);
 if(action){
  NSString *soap=[NSString stringWithFormat:@"<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:%@ xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\"><InstanceID>0</InstanceID>%@</u:%@></s:Body></s:Envelope>",action,args,action];
  hs=curl_slist_append(hs,"Content-Type: text/xml; charset=utf-8");
  hs=curl_slist_append(hs,[[NSString stringWithFormat:@"SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#%@\"",action] UTF8String]);
  curl_easy_setopt(c,CURLOPT_HTTPHEADER,hs);
  curl_easy_setopt(c,CURLOPT_POSTFIELDS,[soap UTF8String]);
 }
 CURLcode result=curl_easy_perform(c);long status=0;
 curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status);
 curl_easy_cleanup(c);curl_slist_free_all(hs);
 return result==CURLE_OK && status>=200 && status<300?data:nil;
}
static BOOL sa_same(NSURL *url,NSString *ip){
 return [[url scheme] isEqual:@"http"] && [[url host] isEqual:ip] && ![url user];
}
static NSURL *sa_find(SATx *s,NSString *ip){
 int fd=sa_socket(SOCK_DGRAM);if(fd<0)return nil;
 struct sockaddr_in dest=s->target;dest.sin_port=htons(1900);
 struct in_addr nic;inet_pton(AF_INET,s->local,&nic);
 setsockopt(fd,IPPROTO_IP,IP_MULTICAST_IF,&nic,sizeof nic);
 const char *msg="M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: ssdp:all\r\n\r\n";
 for(int i=0;i<2;i++){
  sendto(fd,msg,strlen(msg),0,(struct sockaddr*)&dest,sizeof dest);
  inet_pton(AF_INET,"239.255.255.250",&dest.sin_addr);
 }
 NSURL *url=nil;NSDate *limit=[NSDate dateWithTimeIntervalSinceNow:3];
 while(!url && [limit timeIntervalSinceNow]>0){
  struct pollfd p={fd,POLLIN,0};if(poll(&p,1,100)<=0)continue;
  char buf[4096];socklen_t len=sizeof dest;
  int n=recvfrom(fd,buf,sizeof buf-1,0,(struct sockaddr*)&dest,&len);
  if(n<=0||dest.sin_addr.s_addr!=s->target.sin_addr.s_addr)continue;
  buf[n]=0;char *save=NULL;
  for(char *line=strtok_r(buf,"\r\n",&save);line;line=strtok_r(NULL,"\r\n",&save)){
   if(strncasecmp(line,"location:",9))continue;
   NSString *v=[NSString stringWithUTF8String:line+9];if(!v)continue;
   NSURL *u=[NSURL URLWithString:[v stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]]];
   if(sa_same(u,ip))url=u;
  }
 }
 close(fd);if(!url)return nil;
 NSData *d=sa_http(url,nil,nil);if(!d)return nil;
 NSString *xml=[[[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] autorelease];
 if(!xml || [xml rangeOfString:@"<!DOCTYPE" options:NSCaseInsensitiveSearch].location!=NSNotFound)return nil;
 NSXMLDocument *doc=[[[NSXMLDocument alloc] initWithXMLString:xml options:0 error:NULL] autorelease];
 NSArray *paths=[doc nodesForXPath:@"//*[local-name()='service'][contains(*[local-name()='serviceType'],':AVTransport:')]/*[local-name()='controlURL']" error:NULL];
 for(NSXMLNode *node in paths){
  NSURL *control=[[NSURL URLWithString:[node stringValue] relativeToURL:url] absoluteURL];
  if(sa_same(control,ip))return control;
 }
 return nil;
}
@interface SAPlay : NSObject {
 @public NSURL *url;NSString *uri;volatile int result;
}
-(void)play:(id)unused;
@end
@implementation SAPlay
-(void)play:(id)unused {
 NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
 NSString *args=[NSString stringWithFormat:@"<CurrentURI>%@</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>",uri];
 result=sa_http(url,@"SetAVTransportURI",args) && sa_http(url,@"Play",@"<Speed>1</Speed>")?1:-1;
 [pool drain];
}
-(void)dealloc{[url release];[uri release];[super dealloc];}
@end
