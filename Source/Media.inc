// Bounded HTTP input shared by live PCM and FFmpeg. No AVIO filesystem,
// protocol handlers, redirects or nested URLs. Only the player thread decodes.
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <sys/select.h>

typedef struct {
  Stream *stream;
  const char *url;
  CURLM *multi;
  CURL *easy;
  struct curl_slist *fields;
  int running, blocked, failed, range, partial, wav_hint;
  int64_t length, pos, skip;
  char request[48];
  unsigned char data[65536];
  size_t begin, end;
} Input;

static int interrupted(void *opaque) {
  Input *in = opaque;
  return cancelled(in->stream);
}
static size_t incoming(char *data, size_t unit, size_t count, void *ctx) {
  Input *in = ctx;
  size_t len = unit * count;
  if (len > sizeof(in->data) - in->end) {
    in->blocked = 1;
    return CURL_WRITEFUNC_PAUSE;
  }
  char ip[16]={0};
  sscanf(in->url,"http://%15[0-9.]",ip);
  meter_receive(SnowHTTP,(int)len,0,0,ip,0,0,0);
  size_t skip = in->skip < (int64_t)len ? (size_t)in->skip : len;
  in->skip -= skip;
  memcpy(in->data + in->end, data + skip, len - skip);
  in->end += len - skip;
  return len;
}
static size_t fields(char *data, size_t unit, size_t count, void *ctx) {
  Input *in = ctx;
  size_t len = unit * count;
  char line[256];
  if (len >= sizeof(line))
    return len;
  memcpy(line, data, len);
  line[len] = 0;
  if (!strncasecmp(line, "HTTP/", 5)) {
    char *p = strchr(line, ' ');
    int code = p ? atoi(p) : 0;
    if (code == 206) {
      in->partial = in->range = 1;
      in->skip = 0;
    } else if (code != 200 && code != 100)
      return 0;
  }
  if (!strncasecmp(line, "Accept-Ranges:", 14) && strstr(line, "bytes"))
    in->range = 1;
  if (!in->partial && !strncasecmp(line, "Content-Length:", 15))
    in->length = strtoll(line + 15, NULL, 10);
  if (!strncasecmp(line, "Content-Type:", 13)) {
    char type[256];
    size_t used = 0;
    for (size_t i = 13; i < len; i++)
      if (data[i] > ' ')
        type[used++] = data[i];
    type[used] = 0;
    if (!strncasecmp(type, "audio/vnd.wave", 14) ||
        !strncasecmp(type, "audio/wav", 9) ||
        !strncasecmp(type, "audio/x-wav", 11))
      in->wav_hint = 1;
    if (!strncasecmp(type, "audio/L16", 9) &&
        (type[9] == 0 || type[9] == ';')) {
      int rate = 44100, channels = 2;
      for (char *p = strchr(type, ';'); p; p = strchr(p + 1, ';')) {
        if (!strncasecmp(p + 1, "rate=", 5))
          rate = atoi(p + 6);
        if (!strncasecmp(p + 1, "channels=", 9))
          channels = atoi(p + 10);
      }
      if ((rate != 44100 && rate != 48000) || channels != 2)
        return 0;
      in->stream->raw = 1;
      in->stream->rate = rate;
    }
  }
  return len;
}
static void disconnect_http(Input *in) {
  if (in->easy) {
    if (in->multi)
      curl_multi_remove_handle(in->multi, in->easy);
    curl_easy_cleanup(in->easy);
    in->easy = NULL;
  }
  if (in->multi)
    curl_multi_cleanup(in->multi);
  in->multi = NULL;
  curl_slist_free_all(in->fields);
  in->fields = NULL;
}
static int connect_http(Input *in, int64_t pos) {
  disconnect_http(in);
  in->blocked = in->failed = in->partial = 0;
  in->begin = in->end = 0;
  in->pos = in->skip = pos;
  CURL *c = in->easy = curl_easy_init();
  in->multi = curl_multi_init();
  if (!c || !in->multi || !dlna_route(c))
    return 0;
  in->fields = curl_slist_append(NULL, "transferMode.dlna.org: Streaming");
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, in->fields);
  curl_easy_setopt(c, CURLOPT_URL, in->url);
  curl_easy_setopt(c, CURLOPT_PROXY, "");
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 5L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
  curl_easy_setopt(c, CURLOPT_USERAGENT, SERVER);
  if (pos > 0) {
    snprintf(in->request, sizeof(in->request), "%lld-", (long long)pos);
    curl_easy_setopt(c, CURLOPT_RANGE, in->request);
  }
  curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, fields);
  curl_easy_setopt(c, CURLOPT_HEADERDATA, in);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, incoming);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, in);
  in->running = 1;
  return curl_multi_add_handle(in->multi, c) == CURLM_OK;
}
static int fill(Input *in) {
  if (in->end > in->begin)
    return 1;
  in->begin = in->end = 0;
  if (in->blocked) {
    in->blocked = 0;
    if (curl_easy_pause(in->easy, CURLPAUSE_CONT) != CURLE_OK)
      return -1;
  }
  while (!in->end && in->running) {
    if (interrupted(in))
      return -1;
    CURLMcode rc = curl_multi_perform(in->multi, &in->running);
    if (rc == CURLM_CALL_MULTI_PERFORM)
      continue;
    if (rc != CURLM_OK)
      return -1;
    if (!in->running) {
      int n;
      CURLMsg *msg;
      while ((msg = curl_multi_info_read(in->multi, &n)))
        if (msg->msg == CURLMSG_DONE && msg->data.result != CURLE_OK)
          in->failed = 1;
    } else if (!in->end) {
      fd_set r, w, e;
      FD_ZERO(&r);
      FD_ZERO(&w);
      FD_ZERO(&e);
      int maxfd = -1;
      struct timeval tv = {0, 100000};
      if (curl_multi_fdset(in->multi, &r, &w, &e, &maxfd) != CURLM_OK ||
          maxfd >= FD_SETSIZE)
        return -1;
      if (select(maxfd + 1, &r, &w, &e, &tv) < 0 && errno != EINTR)
        return -1;
    }
  }
  return in->end ? 1 : in->failed ? -1 : 0;
}
static int read_media(void *ctx, uint8_t *out, int n) {
  Input *in = ctx;
  int status = fill(in);
  if (status <= 0)
    return status ? AVERROR(EIO) : AVERROR_EOF;
  if ((size_t)n > in->end - in->begin)
    n = (int)(in->end - in->begin);
  memcpy(out, in->data + in->begin, n);
  in->begin += n;
  in->pos += n;
  return n;
}
static int64_t seek_media(void *ctx, int64_t pos, int whence) {
  Input *in = ctx;
  whence &= ~AVSEEK_FORCE;
  if (whence == AVSEEK_SIZE)
    return in->length > 0 ? in->length : AVERROR(ENOSYS);
  if (!in->range || in->length <= 0 || whence != SEEK_SET || pos < 0 ||
      pos >= in->length || interrupted(in))
    return AVERROR(EINVAL);
  if (pos >= in->pos && pos - in->pos <= (int64_t)(in->end - in->begin)) {
    in->begin += pos - in->pos;
    in->pos = pos;
    return pos;
  }
  return connect_http(in, pos) ? pos : AVERROR(EIO);
}
static int block(Stream *s, const uint8_t *data, size_t size) {
  while (size) {
    size_t n = sizeof(s->pcm) - s->used;
    if (n > size)
      n = size;
    memcpy(s->pcm + s->used, data, n);
    s->used += n;
    data += n;
    size -= n;
    if (s->used == sizeof(s->pcm) && !submit(s))
      return 0;
  }
  return 1;
}
static int live(Input *in) {
  Stream *s = in->stream;
  pthread_mutex_lock(&lock);
  if (s->ticket == generation)
    media_type = s->raw ? (s->rate == 48000 ? "audio/L16;rate=48000;channels=2"
                                            : "audio/L16;rate=44100;channels=2")
                        : "audio/wav";
  pthread_mutex_unlock(&lock);
  int rc;
  while ((rc = fill(in)) > 0) {
    const unsigned char *p = in->data + in->begin;
    size_t left = in->end - in->begin;
    while (!s->ready) {
      if (!s->raw) {
        if (!left)
          break;
        if (s->have == sizeof(s->header))
          return 0;
        s->header[s->have++] = *p++;
        left--;
        int result = wav(s);
        if (result < 0)
          return 0;
        if (!result)
          continue;
      }
      if (!open_output(s))
        return 0;
      s->ready = 1;
    }
    if (!block(s, p, left))
      return 0;
    in->begin = in->end;
  }
  return !rc;
}
static int no_external(AVFormatContext *ctx, AVIOContext **pb, const char *url,
                       int flags, AVDictionary **opts) {
  return AVERROR(EACCES);
}
static int decode(Input *in, int offset) {
  Stream *s = in->stream;
  AVFormatContext *fmt = avformat_alloc_context();
  AVCodecContext *codec = NULL;
  AVPacket *pkt = av_packet_alloc();
  AVFrame *frame = av_frame_alloc();
  SwrContext *swr = NULL;
  uint8_t *buf = av_malloc(32768);
  AVIOContext *io =
      buf ? avio_alloc_context(buf, 32768, 0, in, read_media, NULL, seek_media)
          : NULL;
  int ok = 0;
  if (!io)
    av_free(buf);
  if (!fmt || !io || !pkt || !frame)
    goto done;
  io->seekable = (in->range && in->length > 0) ? AVIO_SEEKABLE_NORMAL : 0;
  fmt->pb = io;
  fmt->io_open = no_external;
  fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
  fmt->interrupt_callback = (AVIOInterruptCB){interrupted, in};
  fmt->probesize = 128 * 1024;
  fmt->max_analyze_duration = 500000;
  fmt->max_streams = 16;
  if (avformat_open_input(&fmt, NULL, NULL, NULL) < 0 ||
      avformat_find_stream_info(fmt, NULL) < 0)
    goto done;
  const AVCodec *dec = NULL;
  int idx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &dec, 0);
  if (idx < 0 || !dec)
    goto done;
  AVStream *track = fmt->streams[idx];
  codec = avcodec_alloc_context3(dec);
  if (!codec || avcodec_parameters_to_context(codec, track->codecpar) < 0)
    goto done;
  codec->thread_count = 1;
  codec->pkt_timebase = track->time_base;
  if (avcodec_open2(codec, dec, NULL) < 0)
    goto done;
  int64_t start = track->start_time == AV_NOPTS_VALUE ? 0 : track->start_time;
  int64_t target = av_rescale_q(offset, (AVRational){1, 1}, track->time_base);
  int64_t length = fmt->duration > 0 ? fmt->duration / AV_TIME_BASE : 0;
  pthread_mutex_lock(&lock);
  if (generation == s->ticket) {
    switch (codec->codec_id) {
    case AV_CODEC_ID_MP3:
    case AV_CODEC_ID_MP2:
      media_type = "audio/mpeg";
      break;
    case AV_CODEC_ID_FLAC:
      media_type = "audio/flac";
      break;
    case AV_CODEC_ID_AAC:
    case AV_CODEC_ID_ALAC:
      media_type =
          !strcmp(fmt->iformat->name, "aac") ? "audio/aac" : "audio/mp4";
      break;
    case AV_CODEC_ID_VORBIS:
    case AV_CODEC_ID_OPUS:
      media_type = "audio/ogg";
      break;
    case AV_CODEC_ID_WMAV1:
    case AV_CODEC_ID_WMAV2:
      media_type = "audio/x-ms-wma";
      break;
    default:
      media_type = "audio/wav";
    }
    duration = length > 0 && length < INT_MAX ? (int)length : 0;
    seekable = in->length > 0;
    revisions[0]++;
  }
  pthread_mutex_unlock(&lock);
  int moved =
      offset && io->seekable && start <= INT64_MAX - target &&
      av_seek_frame(fmt, idx, start + target, AVSEEK_FLAG_BACKWARD) >= 0;
  int64_t skip = -1;
  int eof = 0;
  while (!cancelled(s)) {
    int ret = avcodec_receive_frame(codec, frame);
    if (ret == AVERROR_EOF) {
      ok = 1;
      break;
    }
    if (ret == AVERROR(EAGAIN) && !eof) {
      int got = av_read_frame(fmt, pkt);
      if (got == AVERROR_EOF) {
        eof = 1;
        if (avcodec_send_packet(codec, NULL) < 0)
          break;
      } else if (got < 0)
        break;
      else {
        int rc = pkt->stream_index == idx ? avcodec_send_packet(codec, pkt) : 0;
        av_packet_unref(pkt);
        if (rc < 0)
          break;
      }
      continue;
    }
    if (ret < 0)
      break;
    if (frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC)
      av_channel_layout_default(&frame->ch_layout,
                                frame->ch_layout.nb_channels);
    if (!s->ready) {
      if (frame->sample_rate < 8000 || frame->sample_rate > 192000 ||
          frame->ch_layout.nb_channels < 1 || frame->ch_layout.nb_channels > 8)
        break;
      s->rate = frame->sample_rate;
      AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
      if (swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, s->rate,
                              &frame->ch_layout, frame->format, s->rate, 0,
                              NULL) < 0 ||
          swr_init(swr) < 0 || !open_output(s))
        break;
      s->ready = 1;
      skip = (int64_t)offset * s->rate;
      if (moved) {
        double t = frame->best_effort_timestamp == AV_NOPTS_VALUE
                       ? offset
                       : ((double)frame->best_effort_timestamp - start) *
                             av_q2d(track->time_base);
        skip = (t >= 0 && t < offset) ? (int64_t)((offset - t) * s->rate) : 0;
      }
    }
    AVFrame *out = av_frame_alloc();
    if (!out)
      break;
    out->ch_layout = (AVChannelLayout)AV_CHANNEL_LAYOUT_STEREO;
    out->format = AV_SAMPLE_FMT_S16;
    out->sample_rate = s->rate;
    int res = swr_convert_frame(swr, out, frame);
    if (res < 0) {
      av_frame_free(&out);
      break;
    }
    int drop = skip > out->nb_samples ? out->nb_samples : (int)skip;
    skip -= drop;
    int sent = block(s, out->data[0] + 4 * drop, (out->nb_samples - drop) * 4);
    av_frame_free(&out);
    av_frame_unref(frame);
    if (!sent)
      break;
  }
done:
  avcodec_free_context(&codec);
  avformat_close_input(&fmt);
  if (io)
    av_freep(&io->buffer);
  avio_context_free(&io);
  av_packet_free(&pkt);
  av_frame_free(&frame);
  swr_free(&swr);
  return ok;
}
static int play_media(Stream *s, const char *url, int offset) {
  Input *in = calloc(1, sizeof(Input));
  if (!in)
    return 0;
  in->stream = s;
  in->url = url;
  int ok = 0;
  if (connect_http(in, 0) && fill(in) > 0) {
    // Stream To Speaker supplies a synthetic 4 GiB length for live WAV.
    int wave = (in->wav_hint ||
                !memcmp(in->data, "RIFF", in->end < 4 ? in->end : 4)) &&
               (in->length <= 0 || in->length >= 0xffff0000LL);
    if (s->raw || wave)
      ok = live(in);
    else
      ok = decode(in, offset);
    if (ok && s->ready)
      ok = submit(s);
  }
  disconnect_http(in);
  free(in);
  return ok;
}
