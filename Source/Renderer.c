// SnowAir UPnP AV audio renderer. One pull stream per receiver.
// MIT license. No multicast traffic or SOAP callbacks leave the local IPv4 LAN.
#include <arpa/inet.h>
#include <curl/curl.h>
#include <errno.h>
#include <expat.h>
#include <ifaddrs.h>
#include <limits.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <AudioToolbox/AudioToolbox.h>
#endif

#include "Interface.h"
#include "Buffer.h"
#include <math.h>
#include "Meter.inc"
#define GROUP "239.255.255.250"
#define SERVER "MacOS/10.6 UPnP/1.0 SnowAir/0.7"
#define SERVICE "urn:schemas-upnp-org:service:"
#define DEVICE "urn:schemas-upnp-org:device:MediaRenderer:1"
#define SINK                                                                   \
  "http-get:*:audio/vnd.wave:*,http-get:*:audio/wav:*,http-get:*:audio/"       \
  "x-wav:*,http-get:*:audio/wave:*,http-get:*:audio/"                          \
  "L16;rate=44100;channels=2:*,http-get:*:audio/L16;rate=48000;channels=2:*,"  \
  "http-get:*:audio/mpeg:DLNA.ORG_PN=MP3,http-get:*:audio/mpeg:*,"             \
  "http-get:*:audio/mp4:DLNA.ORG_PN=AAC_ISO,http-get:*:audio/mp4:*,"           \
  "http-get:*:audio/aac:*,http-get:*:audio/x-m4a:*,http-get:*:audio/x-aac:*,"  \
  "http-get:*:audio/flac:*,http-get:*:audio/x-flac:*,http-get:*:audio/ogg:*,"  \
  "http-get:*:audio/x-ms-wma:*"
#define COUNT(x) (sizeof(x) / sizeof(*x))
static const char *services[] = {"AVTransport", "RenderingControl",
                                 "ConnectionManager"};
static const char *targets[] = {"upnp:rootdevice",
                                NULL,
                                DEVICE,
                                SERVICE "AVTransport:1",
                                SERVICE "RenderingControl:1",
                                SERVICE "ConnectionManager:1"};
static char udn[64], friendly[512];
static int listener = -1, ssdp = -1, http_port;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t command = PTHREAD_COND_INITIALIZER;
static int playing, airplay, level = 100, mute;
static unsigned generation;
static char uri[2048];
static uint64_t frames;
static int sample_rate, paused, duration, seekable, position, failed;
static const char *media_type = "audio/wav";
static char metadata[8192], next_uri[2048], next_meta[8192];
static unsigned revisions[3];
static const char *state(void) {
  return paused    ? "PAUSED_PLAYBACK"
         : playing ? "PLAYING"
         : *uri    ? "STOPPED"
                   : "NO_MEDIA_PRESENT";
}
static const char *actions(void) {
  if (!*uri || airplay)
    return "";
  if (paused)
    return seekable ? "Play,Stop,Seek" : "Play,Stop";
  if (playing)
    return seekable ? "Pause,Stop,Seek" : "Pause,Stop";
  return seekable ? "Play,Seek" : "Play";
}
static void start_playback(void) {
  paused = failed = 0;
  playing = 1;
  generation++;
  frames = 0;
  pthread_cond_broadcast(&command);
  fprintf(stderr, "SnowAir: UPnP connecting\n");
}
static void set_track(const char *name, const char *meta) {
  media_type = "audio/wav";
  strcpy(uri, name);
  strcpy(metadata, meta);
  next_uri[0] = next_meta[0] = 0;
  duration = seekable = position = failed = sample_rate = 0;
  frames = 0;
}
static int seconds(void) {
  return position + (sample_rate ? (int)(frames / sample_rate) : 0);
}
static void clock_text(char *out, int t) {
  snprintf(out, 24, "%02d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
}
static void halt(void) {
  if (playing)
    fprintf(stderr, "SnowAir: UPnP stopped\n");
  playing = paused = position = 0;
  frames = 0;
  revisions[0]++;
  generation++;
  pthread_cond_signal(&command);
}
// Called only at stream boundaries, outside CoreAudio's render callback.
void snow_air(int active) {
  pthread_mutex_lock(&lock);
  if (active != airplay) {
    if (active)
      halt();
    airplay = active;
    revisions[0]++;
    fprintf(stderr, "SnowAir: AirPlay %s\n", active ? "playing" : "stopped");
  }
  pthread_mutex_unlock(&lock);
}

typedef struct { int bytes; unsigned char data[4096]; } PcmBlock;
typedef struct {
  void *fifo;
  unsigned ticket;
  int rate, raw, ready, fastUDP;
  unsigned char header[65536], pcm[4096];
  size_t have, used, offset;
#ifdef __APPLE__
  AudioQueueRef queue;
  AudioQueueBufferRef freebuf[4];
  int available, started;
  uint64_t submittedFrames, returnedFrames;
  pthread_mutex_t qlock;
#endif
} Stream;

static int cancelled(Stream *s) {
  pthread_mutex_lock(&lock);
  int stop = s->ticket != generation || !playing;
  pthread_mutex_unlock(&lock);
  return stop;
}
#ifdef __APPLE__
static void returned(void *ctx, AudioQueueRef queue, AudioQueueBufferRef buf) {
  Stream *s = ctx;
  pthread_mutex_lock(&s->qlock);
  s->returnedFrames+=buf->mAudioDataByteSize/4;
  s->freebuf[s->available++] = buf;
  pthread_mutex_unlock(&s->qlock);
}
static int device_open(Stream *s) {
  AudioStreamBasicDescription fmt = {0};
  fmt.mFormatID = kAudioFormatLinearPCM;
  fmt.mSampleRate = s->rate;
  fmt.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
  fmt.mBytesPerPacket = fmt.mBytesPerFrame = 4;
  fmt.mFramesPerPacket = 1;
  fmt.mChannelsPerFrame = 2;
  fmt.mBitsPerChannel = 16;
  if (AudioQueueNewOutput(&fmt, returned, s, NULL, NULL, 0, &s->queue))
    return 0;
  const char *uid = getenv("SNOW_UID");
  if (uid && *uid) {
    CFStringRef key =
        CFStringCreateWithCString(NULL, uid, kCFStringEncodingUTF8);
    if (!key)
      return 0;
    OSStatus result = AudioQueueSetProperty(
        s->queue, kAudioQueueProperty_CurrentDevice, &key, sizeof(key));
    CFRelease(key);
    if (result)
      return 0;
  }
  for (int i = 0; i < 4; i++) {
    if (AudioQueueAllocateBuffer(s->queue, sizeof(s->pcm), &s->freebuf[i]))
      return 0;
    s->available++;
  }
  return 1;
}
static int output(Stream *s, unsigned char *pcm, int bytes) {
  AudioQueueBufferRef b = NULL;
  for (int i = 0; i < (s->fastUDP ? 3000 : 600) && !cancelled(s); i++) {
    pthread_mutex_lock(&s->qlock);
    if (s->available)
      b = s->freebuf[--s->available];
    pthread_mutex_unlock(&s->qlock);
    if (b)
      break;
    usleep(s->fastUDP ? 1000 : 5000);
  }
  if (!b)
    return 0;
  memcpy(b->mAudioData, pcm, bytes);
  b->mAudioDataByteSize = bytes;
  if (AudioQueueEnqueueBuffer(s->queue, b, 0, NULL))
    return 0;
  s->submittedFrames+=bytes/4;
  if (!s->started) {
    if (AudioQueueStart(s->queue, NULL))
      return 0;
    s->started = 1;
  }
  return 1;
}
static void close_output(Stream *s) {
  if (s->queue) {
    for (int i = 0; i < 100 && s->started && !cancelled(s); i++) {
      pthread_mutex_lock(&s->qlock);
      int drained = s->available == 4;
      pthread_mutex_unlock(&s->qlock);
      if (drained)
        break;
      usleep(5000);
    }
    AudioQueueStop(s->queue, true);
    AudioQueueDispose(s->queue, true);
  }
  pthread_mutex_destroy(&s->qlock);
}
#else
// Linux integration test sink
static int device_open(Stream *s) { return 1; }
static int output(Stream *s, unsigned char *pcm, int bytes) {
  return fwrite(pcm, 1, bytes, stdout) == (size_t)bytes && !fflush(stdout);
}
static void close_output(Stream *s) {}
#endif

#include "Playback.inc"
static unsigned le32(const unsigned char *p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24);
}
// Incrementally locate the first data chunk. Stream To Speaker sets a virtual
// four-gigabyte length, so never allocate from the declared RIFF size.
static int wav(Stream *s) {
  const unsigned char *h = s->header;
  if (s->have < 12)
    return 0;
  if (memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
    return -1;
  for (size_t i = s->offset ? s->offset : 12; i + 8 <= s->have;) {
    unsigned n = le32(h + i + 4);
    if (!memcmp(h + i, "data", 4))
      return s->rate ? 1 : -1;
    if (n > sizeof(s->header) - i - 8)
      return -1;
    if (i + 8 + n > s->have)
      return 0;
    if (!memcmp(h + i, "fmt ", 4)) {
      if (n < 16 || le32(h + i + 8) != 0x20001 || le32(h + i + 20) != 0x100004)
        return -1;
      s->rate = le32(h + i + 12);
      if (s->rate != 44100 && s->rate != 48000)
        return -1;
    }
    i += 8 + n + (n & 1);
    s->offset = i;
  }
  return 0;
}
static int dlna_pin(void *unused,curl_socket_t fd,curlsocktype type) {
  return snow_pin(fd,"SNOW_IF_DLNA") ? 1 : 0;
}
static int dlna_route(CURL *c) {
  if(!snow_if("SNOW_IF_DLNA")) return 1;
  struct in_addr ip;
  char address[INET_ADDRSTRLEN];
  return !snow_address("SNOW_IF_DLNA",&ip) &&
    inet_ntop(AF_INET,&ip,address,sizeof address) &&
    !curl_easy_setopt(c,CURLOPT_INTERFACE,address) &&
    !curl_easy_setopt(c,CURLOPT_SOCKOPTFUNCTION,dlna_pin);
}
#include "Media.inc"
static void *player(void *unused) {
  snow_audio_priority("DLNA decoder");
  for (;;) {
    char url[sizeof(uri)];
    Stream s = {0};
    pthread_mutex_lock(&lock);
    while (!playing)
      pthread_cond_wait(&command, &lock);
    s.ticket = generation;
    int offset = position;
    strcpy(url, uri);
    pthread_mutex_unlock(&lock);
#ifdef __APPLE__
    pthread_mutex_init(&s.qlock, NULL);
#endif
    int ok = play_media(&s, url, offset);
    if (!finish_output(&s)) ok=0;
    pthread_mutex_lock(&lock);
    if (generation == s.ticket) {
      int bad = !ok || !frames;
      halt();
      if (bad) {
        failed = 1;
        fprintf(stderr,
                "SnowAir: UPnP stream failed (HTTP, codec or audio output)\n");
      } else if (*next_uri && !airplay) {
        set_track(next_uri, next_meta);
        start_playback();
      }
    }
    pthread_mutex_unlock(&lock);
  }
  return NULL;
}

#define SCHEMA "urn:schemas-upnp-org:"
#define SOAP "http://schemas.xmlsoap.org/soap/envelope/"
#define SPEC "<specVersion><major>1</major><minor>0</minor></specVersion>"
static int escape(char *out, size_t cap, const char *str) {
  size_t pos = 0;
  for (; *str; str++) {
    const char *replacement = *str == '&'   ? "&amp;"
                              : *str == '<' ? "&lt;"
                              : *str == '>' ? "&gt;"
                                            : NULL;
    size_t len = replacement ? strlen(replacement) : 1;
    if (pos + len >= cap)
      return 0;
    memcpy(out + pos, replacement ? replacement : str, len);
    pos += len;
  }
  out[pos] = 0;
  return 1;
}
static void sendall(int fd, const char *str) {
  size_t n = strlen(str);
  while (n) {
    ssize_t sent = send(fd, str, n, 0);
    if (sent <= 0)
      break;
    n -= sent;
    str += sent;
  }
}
static void reply(int fd, int status, const char *body) {
  char head[320];
  snprintf(head, sizeof(head),
           "HTTP/1.1 %d %s\r\nContent-Type: text/xml; "
           "charset=\"utf-8\"\r\nContent-Length: %lu\r\nServer: " SERVER
           "\r\nConnection: close\r\nEXT:\r\n\r\n",
           status, status == 200 ? "OK" : "Error", (unsigned long)strlen(body));
  sendall(fd, head);
  sendall(fd, body);
}
static void description(int fd) {
  char body[4096];
  snprintf(
      body, sizeof(body),
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?><root "
      "xmlns=\"urn:schemas-upnp-org:device-1-0\">" SPEC
      "<device><deviceType>" DEVICE
      "</deviceType><dlna:X_DLNADOC "
      "xmlns:dlna=\"urn:schemas-dlna-org:device-1-0\">DMR-1.50</"
      "dlna:X_DLNADOC><friendlyName>%s</friendlyName><manufacturer>SnowAir</"
      "manufacturer><modelName>SnowAir "
      "PCM</modelName><UDN>%s</UDN><serviceList>",
      friendly, udn);
  for (int j = 0; j < 3; j++) {
    const char *s = services[j];
    size_t n = strlen(body);
    snprintf(body + n, sizeof(body) - n,
             "<service><serviceType>" SERVICE
             "%s:1</serviceType><serviceId>urn:upnp-org:serviceId:%s</"
             "serviceId><SCPDURL>/%s.xml</SCPDURL><controlURL>/%s</"
             "controlURL><eventSubURL>/events/%s</eventSubURL></service>",
             s, s, s, s, s);
  }
  strcat(body, "</serviceList></device></root>");
  reply(fd, 200, body);
}
#include "Services.inc"

typedef struct {
  XML_Parser parser;
  int depth, invalid;
  char action[64], value[2048], meta[8192], unit[32], *field;
  size_t capacity;
} Request;
static void begin(void *ctx, const char *tag, const char **atts) {
  Request *r = ctx;
  r->depth++;
  const char *name = strrchr(tag, '|');
  name = name ? name + 1 : tag;
  if (r->depth > 12 || (r->depth == 1 && strcmp(tag, SOAP "|Envelope")) ||
      (r->depth == 2 && strcmp(tag, SOAP "|Body")))
    r->invalid = 1;
  if (r->depth == 3) {
    if (*r->action || strlen(name) >= sizeof(r->action))
      r->invalid = 1;
    else
      strcpy(r->action, name);
  }
  if (r->depth == 4) {
    if (!strcmp(name, "CurrentURIMetaData") ||
        !strcmp(name, "NextURIMetaData")) {
      r->field = r->meta;
      r->capacity = sizeof(r->meta);
    } else if (!strcmp(name, "Unit")) {
      r->field = r->unit;
      r->capacity = sizeof(r->unit);
    } else if (!strcmp(name, "CurrentURI") || !strcmp(name, "NextURI") ||
               !strcmp(name, "DesiredVolume") || !strcmp(name, "DesiredMute") ||
               !strcmp(name, "Target") || !strcmp(name, "Speed") ||
               !strcmp(name, "NewPlayMode")) {
      r->field = r->value;
      r->capacity = sizeof(r->value);
    }
  }
}
static void chars(void *ctx, const char *data, int count) {
  Request *r = ctx;
  if (!r->field || r->invalid)
    return;
  size_t len = strlen(r->field);
  if (len + count >= r->capacity) {
    r->invalid = 1;
    return;
  }
  memcpy(r->field + len, data, count);
  r->field[len + count] = 0;
}
static void end(void *ctx, const char *tag) {
  Request *r = ctx;
  if (r->depth == 4)
    r->field = NULL;
  r->depth--;
}
static void dtd(void *ctx, const char *name, const char *sys, const char *pub,
                int internal) {
  Request *r = ctx;
  r->invalid = 1;
  XML_StopParser(r->parser, XML_FALSE);
}
// Only canonical IPv4 literals. Keep event callbacks on the subscriber's
// address. Media may be on a different unicast host on the same LAN.
static int local_url(const char *url, const char *ip, int callback) {
  if (strncmp(url, "http://", 7))
    return 0;
  for (const unsigned char *c = (const unsigned char *)url; *c; c++)
    if (*c <= 32 || *c == 127 || *c == '\\' || *c == '#' || *c == '"')
      return 0;
  const char *p = url + 7;
  size_t n = strcspn(p, ":/");
  char host[INET_ADDRSTRLEN], canonical[INET_ADDRSTRLEN];
  if (!n || n >= sizeof(host))
    return 0;
  memcpy(host, p, n);
  host[n] = 0;
  p += n;
  struct in_addr addr, peer;
  if (inet_pton(AF_INET, host, &addr) != 1 ||
      inet_pton(AF_INET, ip, &peer) != 1 ||
      !inet_ntop(AF_INET, &addr, canonical, sizeof(canonical)) ||
      strcmp(host, canonical))
    return 0;
  if (*p == ':') {
    const char *start = ++p;
    while (*p >= '0' && *p <= '9')
      p++;
    if (p == start || p - start > 5 || atoi(start) < 1 || atoi(start) > 65535)
      return 0;
  }
  if (*p != '/')
    return 0;
  if (callback)
    return !strcmp(host, ip);
  uint32_t h = ntohl(addr.s_addr);
  if (!(h >> 24) || (h >> 24) >= 224 || (h >> 16) == 0xa9fe)
    return 0;
  if (!strcmp(host, ip))
    return 1;
  if ((h >> 24) == 127 && (ntohl(peer.s_addr) >> 24) != 127)
    return 0;
  struct ifaddrs *list;
  if (getifaddrs(&list))
    return 0;
  int ok = 0;
  for (struct ifaddrs *i = list; i; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET)
      continue;
    uint32_t local = ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr;
    if (addr.s_addr == local) {
      ok = 0;
      break;
    }
    if (!snow_match("SNOW_IF_DLNA",i->ifa_name) || !i->ifa_netmask || !(i->ifa_flags & IFF_UP) ||
        (i->ifa_flags & IFF_POINTOPOINT))
      continue;
    uint32_t mask = ((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr;
    if (mask && !((addr.s_addr ^ local) & mask) &&
        !((peer.s_addr ^ local) & mask) && (addr.s_addr & ~mask) &&
        ((addr.s_addr | mask) != UINT32_MAX))
      ok = 1;
  }
  freeifaddrs(list);
  return ok;
}
static int parse_time(const char *v) {
  int h, m, s, n = 0;
  if (sscanf(v, "%5d:%2d:%2d%n", &h, &m, &s, &n) != 3 || h < 0 || m < 0 ||
      m > 59 || s < 0 || s > 59)
    return -1;
  if (v[n] == '.') {
    n++;
    n += strspn(v + n, "0123456789");
  }
  return v[n] ? -1 : h * 3600 + m * 60 + s;
}
static void control(int fd, int service, const char *body, int size,
                    const char *ip) {
  Request r = {0};
  r.parser = XML_ParserCreateNS("UTF-8", '|');
  if (!r.parser) {
    reply(fd, 500, "");
    return;
  }
  XML_SetUserData(r.parser, &r);
  XML_SetElementHandler(r.parser, begin, end);
  XML_SetCharacterDataHandler(r.parser, chars);
  XML_SetStartDoctypeDeclHandler(r.parser, dtd);
  int ok = XML_Parse(r.parser, body, size, 1);
  XML_ParserFree(r.parser);
  if (!ok || r.invalid || !*r.action) {
    reply(fd, 400, "");
    return;
  }
  char fields[108000] = "", response[109000], url[11000], meta[41000],
       next[11000], nextmeta[41000];
  char total[24], elapsed[24];
  int error = 0;
  pthread_mutex_lock(&lock);
  escape(url, sizeof(url), uri);
  escape(meta, sizeof(meta), metadata);
  escape(next, sizeof(next), next_uri);
  escape(nextmeta, sizeof(nextmeta), next_meta);
  clock_text(total, duration);
  clock_text(elapsed, seconds());
#define ACTION(a) (!strcmp(r.action, a))
  if (service == 0) {
    if (ACTION("SetAVTransportURI") || ACTION("SetNextAVTransportURI")) {
      if (*r.value && !local_url(r.value, ip, 0))
        error = 714;
      else if (ACTION("SetNextAVTransportURI")) {
        strcpy(next_uri, r.value);
        strcpy(next_meta, r.meta);
      } else {
        halt();
        set_track(r.value, r.meta);
      }
    } else if (ACTION("Next") || ACTION("Previous")) {
      if (!*uri || airplay || (ACTION("Next") && !*next_uri))
        error = 701;
      else {
        halt();
        if (ACTION("Next"))
          set_track(next_uri, next_meta);
        start_playback();
      }
    } else if (ACTION("Play")) {
      if (*r.value && strcmp(r.value, "1"))
        error = 717;
      else if (!*uri || airplay)
        error = 701;
      else if (paused) {
        paused = 0;
        fprintf(stderr, "SnowAir: UPnP playing PCM (resumed)\n");
        pthread_cond_broadcast(&command);
      } else if (!playing)
        start_playback();
    } else if (ACTION("Pause")) {
      if (!playing)
        error = 701;
      else {
        paused = 1;
        fprintf(stderr, "SnowAir: UPnP paused\n");
      }
    } else if (ACTION("Seek")) {
      int t = parse_time(r.value);
      if (strcmp(r.unit, "REL_TIME") && strcmp(r.unit, "ABS_TIME"))
        error = 710;
      else if (!*uri || airplay || (playing && !seekable))
        error = 701;
      else if (t < 0 || (duration && t >= duration))
        error = 711;
      else {
        int wasPlaying = playing, wasPaused = paused;
        halt();
        position = t;
        if (wasPlaying) {
          start_playback();
          paused = wasPaused;
        }
      }
    } else if (ACTION("Stop")) {
      halt();
      failed = 0;
    } else if (ACTION("GetTransportInfo"))
      snprintf(fields, sizeof(fields),
               "<CurrentTransportState>%s</"
               "CurrentTransportState><CurrentTransportStatus>%s</"
               "CurrentTransportStatus><CurrentSpeed>1</CurrentSpeed>",
               state(), failed ? "ERROR_OCCURRED" : "OK");
    else if (ACTION("GetMediaInfo"))
      snprintf(
          fields, sizeof(fields),
          "<NrTracks>%d</NrTracks><MediaDuration>%s</"
          "MediaDuration><CurrentURI>%s</CurrentURI><CurrentURIMetaData>%s</"
          "CurrentURIMetaData><NextURI>%s</NextURI><NextURIMetaData>%s</"
          "NextURIMetaData><PlayMedium>NETWORK</"
          "PlayMedium><RecordMedium>NOT_IMPLEMENTED</"
          "RecordMedium><WriteStatus>NOT_IMPLEMENTED</WriteStatus>",
          !!*uri, total, url, meta, next, nextmeta);
    else if (ACTION("GetPositionInfo"))
      snprintf(fields, sizeof(fields),
               "<Track>%d</Track><TrackDuration>%s</"
               "TrackDuration><TrackMetaData>%s</TrackMetaData><TrackURI>%s</"
               "TrackURI><RelTime>%s</RelTime><AbsTime>%s</"
               "AbsTime><RelCount>2147483647</RelCount><AbsCount>2147483647</"
               "AbsCount>",
               !!*uri, total, meta, url, elapsed, elapsed);
    else if (ACTION("GetDeviceCapabilities"))
      strcpy(fields,
             "<PlayMedia>NETWORK</PlayMedia><RecMedia>NOT_IMPLEMENTED</"
             "RecMedia><RecQualityModes>NOT_IMPLEMENTED</RecQualityModes>");
    else if (ACTION("GetTransportSettings"))
      strcpy(fields,
             "<PlayMode>NORMAL</PlayMode><RecQualityMode>NOT_IMPLEMENTED</"
             "RecQualityMode>");
    else if (ACTION("SetPlayMode")) {
      if (strcmp(r.value, "NORMAL"))
        error = 712;
    } else if (ACTION("GetCurrentTransportActions"))
      snprintf(fields, sizeof(fields), "<Actions>%s%s</Actions>", actions(),
               *next_uri ? ",Next" : "");
    else
      error = 401;
  } else if (service == 1) {
    if (ACTION("GetVolume"))
      snprintf(fields, sizeof(fields), "<CurrentVolume>%d</CurrentVolume>",
               level);
    else if (ACTION("SetVolume")) {
      char *endptr;
      long v = strtol(r.value, &endptr, 10);
      if (!*r.value || *endptr || v < 0 || v > 100)
        error = 402;
      else
        level = (int)v;
    } else if (ACTION("GetMute"))
      snprintf(fields, sizeof(fields), "<CurrentMute>%d</CurrentMute>", mute);
    else if (ACTION("SetMute")) {
      if (!strcmp(r.value, "1") || !strcasecmp(r.value, "true"))
        mute = 1;
      else if (!strcmp(r.value, "0") || !strcasecmp(r.value, "false"))
        mute = 0;
      else
        error = 402;
    } else
      error = 401;
  } else if (ACTION("GetProtocolInfo"))
    strcpy(fields, "<Source/><Sink>" SINK "</Sink>");
  else if (ACTION("GetCurrentConnectionIDs"))
    strcpy(fields, "<ConnectionIDs>0</ConnectionIDs>");
  else if (ACTION("GetCurrentConnectionInfo"))
    snprintf(fields, sizeof(fields),
             "<RcsID>0</RcsID><AVTransportID>0</"
             "AVTransportID><ProtocolInfo>http-get:*:%s:*</"
             "ProtocolInfo><PeerConnectionManager/><PeerConnectionID>-1</"
             "PeerConnectionID><Direction>Input</Direction><Status>OK</Status>",
             media_type);
  else
    error = 401;
  if (!error && strncmp(r.action, "Get", 3))
    revisions[service]++;
  pthread_mutex_unlock(&lock);
  if (error)
    snprintf(response, sizeof(response),
             "<s:Envelope xmlns:s=\"" SOAP
             "\"><s:Body><s:Fault><faultcode>s:Client</"
             "faultcode><faultstring>UPnPError</faultstring><detail><UPnPError "
             "xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>%d</"
             "errorCode><errorDescription>%s</errorDescription></UPnPError></"
             "detail></s:Fault></s:Body></s:Envelope>",
             error,
             error == 701   ? "Transition not available"
             : error == 710 ? "Seek mode not supported"
             : error == 711 ? "Illegal seek target"
             : error == 712 ? "Play mode not supported"
             : error == 717 ? "Play speed not supported"
             : error == 714 ? "Unsupported resource"
             : error == 402 ? "Invalid Args"
                            : "Invalid Action");
  else
    snprintf(response, sizeof(response),
             "<s:Envelope xmlns:s=\"" SOAP
             "\"><s:Body><u:%sResponse xmlns:u=\"" SERVICE
             "%s:1\">%s</u:%sResponse></s:Body></s:Envelope>",
             r.action, services[service], fields, r.action);
  reply(fd, error ? 500 : 200, response);
}

static int header(const char *data, const char *key, char *value, size_t cap) {
  size_t len = strlen(key);
  while ((data = strstr(data, "\r\n"))) {
    data += 2;
    if (!*data || *data == '\r')
      break;
    if (!strncasecmp(data, key, len) && data[len] == ':') {
      data += len + 1;
      while (*data == ' ' || *data == '\t')
        data++;
      size_t n = strcspn(data, "\r\n");
      if (n >= cap)
        return 0;
      memcpy(value, data, n);
      value[n] = 0;
      return 1;
    }
  }
  return 0;
}
#include "Events.inc"
static void request(int fd, const char *peer) {
  char data[65537], method[16], path[128], length[16], expect[64], action[256];
  size_t used = 0;
  data[0] = 0;
  while (!strstr(data, "\r\n\r\n")) {
    if (used >= 8192)
      return;
    ssize_t n = recv(fd, data + used, 8192 - used, 0);
    if (n <= 0)
      return;
    used += n;
    data[used] = 0;
  }
  if (sscanf(data, "%15s /%127s", method, path) != 2)
    return;
  if (!strcmp(method, "GET") && !strcmp(path, "device.xml")) {
    description(fd);
    return;
  }
  if (!strcmp(method, "SUBSCRIBE") || !strcmp(method, "UNSUBSCRIBE")) {
    for (int i = 0; i < 3; i++)
      if (!strncmp(path, "events/", 7) && !strcmp(path + 7, services[i])) {
        subscribe(fd, data, peer, i, method[0] == 'U');
        return;
      }
    reply(fd, 404, "");
    return;
  }
  int j;
  for (j = 0; j < 3; j++) {
    char url[64];
    snprintf(url, sizeof(url), "%s.xml", services[j]);
    if (!strcmp(path, url) && !strcmp(method, "GET")) {
      reply(fd, 200, scpd[j]);
      return;
    }
    if (!strcmp(path, services[j]))
      break;
  }
  if (j == 3 || strcmp(method, "POST")) {
    reply(fd, 404, "");
    return;
  }
  if (!header(data, "SOAPAction", action, sizeof(action)) ||
      !header(data, "Content-Length", length, sizeof(length))) {
    reply(fd, 400, "");
    return;
  }
  char *body = strstr(data, "\r\n\r\n") + 4;
  unsigned long size = strtoul(length, NULL, 10);
  if (size > sizeof(data) - 1 - (body - data)) {
    reply(fd, 413, "");
    return;
  }
  if (header(data, "Expect", expect, sizeof(expect)) &&
      !strcasecmp(expect, "100-continue"))
    sendall(fd, "HTTP/1.1 100 Continue\r\n\r\n");
  size_t total = size + (body - data);
  while (used < total) {
    ssize_t n = recv(fd, data + used, total - used, 0);
    if (n <= 0)
      return;
    used += n;
  }
  control(fd, j, body, (int)size, peer);
}
static int lan(const char *key,struct in_addr peer, struct in_addr *local) {
  struct ifaddrs *list;
  if (getifaddrs(&list))
    return 0;
  int ok = 0;
  for (struct ifaddrs *i = list; i; i = i->ifa_next) {
    if (!i->ifa_addr || !i->ifa_netmask || i->ifa_addr->sa_family != AF_INET ||
        !(i->ifa_flags & IFF_UP))
      continue;
    if (!snow_match(key,i->ifa_name) || (i->ifa_flags & IFF_POINTOPOINT))
      continue;
    struct in_addr addr = ((struct sockaddr_in *)i->ifa_addr)->sin_addr;
    uint32_t mask = ((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr;
    if (mask && !((peer.s_addr ^ addr.s_addr) & mask)) {
      *local = addr;
      ok = 1;
      break;
    }
  }
  freeifaddrs(list);
  return ok;
}
static void *http(void *unused) {
  for (;;) {
    struct sockaddr_in peer = {0};
    socklen_t size = sizeof(peer);
    int fd = accept(listener, (struct sockaddr *)&peer, &size);
    if (fd < 0) {
      if (errno == EINTR)
        continue;
      break;
    }
    struct timeval tv = {3, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#ifdef SO_NOSIGPIPE
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
    char ip[INET_ADDRSTRLEN];
    struct in_addr local;
    if (lan("SNOW_IF_DLNA",peer.sin_addr, &local) &&
        inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip)))
      request(fd, ip);
    close(fd);
  }
  return NULL;
}
static void advertise(struct sockaddr_in dst, struct in_addr addr,
                      const char *search, int bye) {
  char ip[INET_ADDRSTRLEN], msg[1200];
  if (!inet_ntop(AF_INET, &addr, ip, sizeof(ip)))
    return;
  for (size_t i = 0; i < COUNT(targets); i++) {
    const char *type = targets[i];
    if (search && strcasecmp(search, "ssdp:all") && strcasecmp(search, type))
      continue;
    char identity[200];
    snprintf(identity, sizeof(identity), "%s%s%s", udn,
             i == 1 ? "" : "::", i == 1 ? "" : type);
    snprintf(msg, sizeof(msg),
             "%s\r\nCACHE-CONTROL: max-age=180\r\nLOCATION: "
             "http://%s:%d/device.xml\r\nSERVER: " SERVER
             "\r\n%s: %s\r\nUSN: %s\r\n%s\r\n\r\n",
             search ? "HTTP/1.1 200 OK"
                    : "NOTIFY * HTTP/1.1\r\nHOST: " GROUP ":1900",
             ip, http_port, search ? "ST" : "NT", type, identity,
             search ? "EXT:"
             : bye  ? "NTS: ssdp:byebye"
                    : "NTS: ssdp:alive");
    sendto(ssdp, msg, strlen(msg), 0, (struct sockaddr *)&dst, sizeof(dst));
  }
}
static void announce(int bye) {
#ifndef __APPLE__
  return;
#endif
  struct ifaddrs *list;
  if (getifaddrs(&list))
    return;
  struct sockaddr_in dst = {0};
#ifdef __APPLE__
  dst.sin_len = sizeof(dst);
#endif
  dst.sin_family = AF_INET;
  dst.sin_addr.s_addr = inet_addr(GROUP);
  dst.sin_port = htons(1900);
  for (struct ifaddrs *i = list; i; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET ||
        !snow_match("SNOW_IF_DLNA",i->ifa_name) || !(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_MULTICAST) ||
        (i->ifa_flags & (IFF_LOOPBACK | IFF_POINTOPOINT)))
      continue;
    struct in_addr addr = ((struct sockaddr_in *)i->ifa_addr)->sin_addr;
    struct ip_mreq m = {dst.sin_addr, addr};
    if (!bye)
      setsockopt(ssdp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m));
    if (!setsockopt(ssdp, IPPROTO_IP, IP_MULTICAST_IF, &addr, sizeof(addr)))
      advertise(dst, addr, NULL, bye);
  }
  freeifaddrs(list);
}
static void goodbye(void) { announce(1); }
static void *discover(void *unused) {
  time_t next = 0;
  for (;;) {
    if (time(NULL) >= next) {
      announce(0);
      next = time(NULL) + 60;
    }
    struct sockaddr_in peer = {0};
    socklen_t size = sizeof(peer);
    char msg[2048], type[160], man[64];
    struct in_addr addr;
    ssize_t n = recvfrom(ssdp, msg, sizeof(msg) - 1, 0,
                         (struct sockaddr *)&peer, &size);
    if (n < 1)
      continue;
    msg[n] = 0;
    if (!strncasecmp(msg, "M-SEARCH * HTTP/1.1", 19) &&
        header(msg, "MAN", man, sizeof(man)) && strstr(man, "ssdp:discover") &&
        header(msg, "ST", type, sizeof(type)) && lan("SNOW_IF_DLNA",peer.sin_addr, &addr))
      advertise(peer, addr, type, 0);
  }
  return NULL;
}
static int endpoint(int kind, int port) {
  int fd = socket(AF_INET, kind, 0);
  if (fd < 0)
    return -1;
  int yes = 1;
  if (kind == SOCK_DGRAM) {
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes));
#endif
    struct timeval tv = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  }
  struct sockaddr_in addr = {0};
#ifdef __APPLE__
  addr.sin_len = sizeof(addr);
#else
  // Keep the Linux test sink off the LAN.
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#endif
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  if (snow_pin(fd,"SNOW_IF_DLNA") ||
      (kind==SOCK_STREAM && snow_address("SNOW_IF_DLNA",&addr.sin_addr)) ||
      bind(fd, (struct sockaddr *)&addr, sizeof(addr))) {
    close(fd);
    return -1;
  }
  return fd;
}
static int launch(void *(*fun)(void *)) {
  pthread_t id;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
  int rc = pthread_create(&id, &attr, fun, NULL);
  pthread_attr_destroy(&attr);
  if (rc)
    return 0;
  pthread_detach(id);
  return 1;
}
int snow_upnp(void) {
  const char *name = getenv("SNOW_UPNP_NAME"), *uuid = getenv("SNOW_UPNP_UUID");
  if (!name || !uuid || strlen(uuid) != 36 ||
      strspn(uuid, "-0123456789abcdefABCDEF") != 36 ||
      !escape(friendly, sizeof(friendly), name))
    return 0;
  snprintf(udn, sizeof(udn), "uuid:%s", uuid);
  targets[1] = udn;
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != 0) {
    fprintf(stderr, "SnowAir: UPnP unavailable (libcurl)\n");
    return 0;
  }
  listener = endpoint(SOCK_STREAM, 0);
  ssdp = endpoint(SOCK_DGRAM, 1900);
  struct sockaddr_in addr = {0};
  socklen_t length = sizeof(addr);
  if (listener < 0 || ssdp < 0 || listen(listener, 12) ||
      getsockname(listener, (struct sockaddr *)&addr, &length)) {
    fprintf(stderr, "SnowAir: UPnP unavailable (%d)\n", errno);
    if (listener >= 0)
      close(listener);
    if (ssdp >= 0)
      close(ssdp);
    return 0;
  }
  http_port = ntohs(addr.sin_port);
  if (!launch(player) || !launch(http) || !launch(discover) ||
      !launch(events)) {
    fprintf(stderr, "SnowAir: UPnP unavailable (threads)\n");
    return 0;
  }
  atexit(goodbye);
  fprintf(stderr, "SnowAir: UPnP ready port %d\n", http_port);
  return 1;
}
#include "Datagram.inc"
