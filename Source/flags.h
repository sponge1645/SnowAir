#define PACKAGE_VERSION "5.8.2"
#define SYSCONFDIR "/etc"
#define CONFIG_MBEDTLS 1
#define CONFIG_HAMMERTON 1
#define CONFIG_DNS_SD 1
#define CONFIG_COREAUDIO 1
#define kAudioObjectPropertyElementMain 0
#include <sys/time.h>
#define clock_gettime(id,t) do {struct timeval v; gettimeofday(&v,0); (t)->tv_sec=v.tv_sec; (t)->tv_nsec=v.tv_usec*1000L;} while(0)
#include <sys/socket.h>
#define kAudioObjectPropertyScopeOutput kAudioDevicePropertyScopeOutput
