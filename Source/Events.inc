// UPnP GENA. Callbacks are pinned to the subscribing peer, never redirected.
// The notification thread takes a snapshot before doing any network I/O.
typedef struct {
  char sid[56], callback[1024], peer[INET_ADDRSTRLEN];
  time_t expires;
  unsigned seq, seen;
  int service;
} Subscription;
static Subscription subs[16];
static unsigned serial;
static void subscribe(int fd, const char *data, const char *peer, int service,
                      int remove) {
  char sid[64] = "", cb[1026] = "", nt[32] = "", ttl[64] = "", response[320];
  int renew = header(data, "SID", sid, sizeof(sid));
  int has = header(data, "CALLBACK", cb, sizeof(cb));
  int type = header(data, "NT", nt, sizeof(nt));
  int seconds = 1800;
  if (header(data, "TIMEOUT", ttl, sizeof(ttl)) &&
      !strncasecmp(ttl, "Second-", 7)) {
    long n = strtol(ttl + 7, NULL, 10);
    if (n > 0 && n <= 1800)
      seconds = (int)n;
  }
  if (renew ? (has || type)
            : (remove || !has || !type || strcasecmp(nt, "upnp:event") ||
               cb[0] != '<' || cb[strlen(cb) - 1] != '>'))
    goto invalid;
  if (!renew) {
    cb[strlen(cb) - 1] = 0;
    if (!local_url(cb + 1, peer, 1))
      goto invalid;
  }
  time_t now = time(NULL);
  pthread_mutex_lock(&lock);
  Subscription *slot = NULL;
  for (size_t i = 0; i < COUNT(subs); i++) {
    Subscription *s = &subs[i];
    if (renew ? (s->expires > now && s->service == service &&
                 !strcmp(peer, s->peer) && !strcmp(sid, s->sid))
              : s->expires <= now) {
      slot = s;
      break;
    }
  }
  if (!slot) {
    pthread_mutex_unlock(&lock);
    goto invalid;
  }
  if (!renew) {
    memset(slot, 0, sizeof(*slot));
    slot->service = service;
    strcpy(slot->peer, peer);
    strcpy(slot->callback, cb + 1);
    snprintf(slot->sid, sizeof(slot->sid), "uuid:%08x-%04x-4%03x-8%03x-%012x",
             (unsigned)now, (unsigned)getpid() & 65535, rand() & 4095,
             rand() & 4095, ++serial);
  }
  slot->expires = remove ? 0 : now + seconds;
  snprintf(response, sizeof(response),
           "HTTP/1.1 200 OK\r\nSID: %s\r\nTIMEOUT: "
           "Second-%d\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
           slot->sid, seconds);
  pthread_mutex_unlock(&lock);
  sendall(
      fd,
      remove
          ? "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
          : response);
  return;
invalid:
  sendall(fd, "HTTP/1.1 412 Precondition Failed\r\nContent-Length: "
              "0\r\nConnection: close\r\n\r\n");
}
#define EVENT_HEAD                                                             \
  "<e:propertyset xmlns:e=\"urn:schemas-upnp-org:event-1-0\"><e:property>"
#define EVENT_END "</e:property></e:propertyset>"
static void event_body(int service, char *xml, size_t capacity) {
  if (service == 2) {
    snprintf(
        xml, capacity,
        EVENT_HEAD
        "<SourceProtocolInfo/></e:property><e:property><SinkProtocolInfo>" SINK
        "</SinkProtocolInfo></e:property><e:property><CurrentConnectionIDs>0</"
        "CurrentConnectionIDs>" EVENT_END);
    return;
  }
  char values[32000], url[12500], total[24], raw[32400], escaped[165000];
  if (service == 0) {
    escape(url, sizeof(url), uri);
    clock_text(total, duration);
    snprintf(values, sizeof(values),
             "<TransportState val=\"%s\"/><TransportStatus "
             "val=\"%s\"/><TransportPlaySpeed val=\"1\"/>"
             "<CurrentTrack val=\"%d\"/><NumberOfTracks "
             "val=\"%d\"/><CurrentTrackDuration val=\"%s\"/>"
             "<CurrentMediaDuration val=\"%s\"/><AVTransportURI "
             "val=\"%s\"/><CurrentTrackURI val=\"%s\"/>"
             "<CurrentPlayMode val=\"NORMAL\"/><CurrentTransportActions "
             "val=\"%s%s\"/>",
             state(), failed ? "ERROR_OCCURRED" : "OK", !!*uri, !!*uri, total,
             total, url, url, actions(), *next_uri ? ",Next" : "");
  } else
    snprintf(values, sizeof(values),
             "<Volume channel=\"Master\" val=\"%d\"/><Mute channel=\"Master\" "
             "val=\"%d\"/>",
             level, mute);
  snprintf(raw, sizeof(raw),
           "<Event xmlns=\"urn:schemas-upnp-org:metadata-1-0/%s/\"><InstanceID "
           "val=\"0\">%s</InstanceID></Event>",
           service ? "RCS" : "AVT", values);
  if (!escape(escaped, sizeof(escaped), raw))
    escaped[0] = 0;
  snprintf(xml, capacity, EVENT_HEAD "<LastChange>%s</LastChange>" EVENT_END,
           escaped);
}
static size_t ignore_body(char *data, size_t size, size_t n, void *ctx) {
  return size * n;
}
static void *events(void *unused) {
  char xml[166000];
  while (1) {
    usleep(120000);
    for (size_t i = 0; i < COUNT(subs); i++) {
      pthread_mutex_lock(&lock);
      Subscription *s = &subs[i];
      if (s->expires <= time(NULL) ||
          (s->seq && s->seen == revisions[s->service])) {
        pthread_mutex_unlock(&lock);
        continue;
      }
      Subscription sub = *s;
      s->seen = revisions[s->service];
      if (!++s->seq)
        s->seq = 1;
      event_body(sub.service, xml, sizeof(xml));
      pthread_mutex_unlock(&lock);
      CURL *c = curl_easy_init();
      if (!c)
        continue;
      if(!dlna_route(c)){curl_easy_cleanup(c); continue;}
      char sid[80], seq[48];
      snprintf(sid, sizeof(sid), "SID: %s", sub.sid);
      snprintf(seq, sizeof(seq), "SEQ: %u", sub.seq);
      struct curl_slist *h = NULL;
      const char *items[] = {"Content-Type: text/xml; charset=\"utf-8\"",
                             "NT: upnp:event",
                             "NTS: upnp:propchange",
                             "Expect:",
                             sid,
                             seq};
      for (size_t j = 0; j < COUNT(items); j++)
        h = curl_slist_append(h, items[j]);
      curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
      curl_easy_setopt(c, CURLOPT_URL, sub.callback);
      curl_easy_setopt(c, CURLOPT_PROXY, "");
      curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
      curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
      curl_easy_setopt(c, CURLOPT_TIMEOUT, 2L);
      curl_easy_setopt(c, CURLOPT_POSTFIELDS, xml);
      curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, "NOTIFY");
      curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, ignore_body);
      CURLcode result = curl_easy_perform(c);
      long code = 0;
      curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
      curl_easy_cleanup(c);
      curl_slist_free_all(h);
      if (result || code / 100 != 2) {
        pthread_mutex_lock(&lock);
        if (!strcmp(sub.sid, s->sid))
          s->expires = 0;
        pthread_mutex_unlock(&lock);
      }
    }
  }
  return NULL;
}
