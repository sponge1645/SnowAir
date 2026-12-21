#ifndef SNOW_INTERFACE_H
#define SNOW_INTERFACE_H
#include <arpa/inet.h>
#include <net/if.h>
#include <ifaddrs.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/socket.h>

// Keep the BSD name in preferences and resolve DHCP addresses on each launch.
static inline const char *snow_if(const char *key) {
  const char *name=getenv(key);
  return name && *name ? name : NULL;
}
static inline int snow_match(const char *key,const char *name) {
  const char *selected=snow_if(key);
  return !selected || !strcmp(name,selected);
}
static inline int snow_address(const char *key,struct in_addr *ip) {
  if(!snow_if(key)) return 0;
  struct ifaddrs *list;
  if(getifaddrs(&list)) return -1;
  int found=0;
  for(struct ifaddrs *i=list;i;i=i->ifa_next) {
    if(!i->ifa_addr || i->ifa_addr->sa_family!=AF_INET ||
       !(i->ifa_flags & IFF_UP) || !snow_match(key,i->ifa_name)) continue;
    *ip=((struct sockaddr_in *)i->ifa_addr)->sin_addr;
    if(ip->s_addr){found=1;break;}
  }
  freeifaddrs(list);
  if(!found){errno=EADDRNOTAVAIL;return -1;}
  return 0;
}
static inline int snow_pin(int fd,const char *key) {
  const char *name=snow_if(key);
  if(!name) return 0;
  unsigned index=if_nametoindex(name);
  if(!index){errno=ENODEV;return -1;}
#ifdef __APPLE__
  return setsockopt(fd,IPPROTO_IP,IP_BOUND_IF,&index,sizeof index);
#else
  // Linux test harness only.
  return setsockopt(fd,SOL_SOCKET,SO_BINDTODEVICE,name,strlen(name)+1);
#endif
}
#endif
