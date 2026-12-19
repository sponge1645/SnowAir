// A bounded queue between the potentially blocking HTTP decoder and the
// device feeder. Only the latter touches AudioQueue and applies volume.
// Each block holds 1024 stereo frames, except the last block of a file.
typedef struct {
  pthread_t thread;
  pthread_mutex_t mutex;
  pthread_cond_t changed;
  PcmBlock *blocks;
  Stream *stream;
  int count, capacity, head, done, broken, queued_bytes;
  int threshold, block_frames, target, observations;
  double phase, ppm, error, reference;
  int previous[2], primed;
  unsigned underruns;
} Playback;

static int meter_kind=SnowHTTP;
static const char *pcm_source = "UPnP";
#include "Live.inc"
static int device_empty(Stream *s) {
#ifdef __APPLE__
  pthread_mutex_lock(&s->qlock);
  int empty = s->live ? (s->started && s->hal->dry && !s->hal->count) : s->available == 4;
  pthread_mutex_unlock(&s->qlock);
  return empty;
#else
  return 1;
#endif
}

static void *feed_device(void *ctx) {
  Playback *p = ctx;
  Stream *s = p->stream;
  int waiting = 1, resumed = 0;
  snow_audio_priority("DLNA output");
  const char *gain = getenv("SNOW_VOLUME");
  int master = gain ? atoi(gain) : 100;
  if (master < 0 || master > 100)
    master = 100;
  while (!cancelled(s)) {
    pthread_mutex_lock(&lock);
    int hold = paused, scale = mute ? 0 : level * master;
    pthread_mutex_unlock(&lock);
    if (hold) {
      resumed = 1;
      usleep(10000);
      continue;
    }

    pthread_mutex_lock(&p->mutex);
    int count = p->count, done = p->done;
    if (!count && done) {
      pthread_mutex_unlock(&p->mutex);
      break;
    }
    if (!count || (waiting && !done && count < p->threshold)) {
      if (!waiting && !count && device_empty(s)) {
        waiting = 1;
        if (!resumed)
          p->underruns++;
        meter_fill(meter_kind,s->rate,0,p->target,p->underruns);
        pthread_mutex_unlock(&p->mutex);
#ifdef __APPLE__
        if (!s->live && s->started && AudioQueuePause(s->queue) == noErr)
          s->started = 0;
#endif
        fprintf(stderr, "SnowAir: %s buffering, underruns=%u\n", pcm_source,
                p->underruns);
      } else {
        // Timed polling only while the device drains. The decoder signals
        // on new data, end of stream and cancellation.
        if (waiting)
          pthread_cond_wait(&p->changed, &p->mutex);
        pthread_mutex_unlock(&p->mutex);
        if (!waiting)
          usleep(4000);
      }
      continue;
    }
    PcmBlock block = p->blocks[p->head];
    p->head = (p->head + 1) % p->capacity;
    int prefill = (int)((int64_t)p->queued_bytes * 250 / s->rate);
    p->queued_bytes -= block.bytes;
    p->count--;
    if(s->live) meter_fill(meter_kind,s->rate,p->queued_bytes,p->target,p->underruns);
    pthread_cond_signal(&p->changed);
    pthread_mutex_unlock(&p->mutex);
    if (waiting) {
      fprintf(stderr,
              "SnowAir: %s playing PCM %d Hz, prefill=%d ms, underruns=%u\n",
              pcm_source, s->rate, prefill, p->underruns);
      waiting = 0;
    }
    resumed = 0;
    for (int i = 0; i < block.bytes; i += 2) {
      int16_t val =
          (int16_t)(block.data[i + s->raw] | block.data[i + 1 - s->raw] << 8);
      val = (int16_t)(val * scale / 10000);
      memcpy(block.data + i, &val, 2);
    }

    if (!output(s, block.data, block.bytes)) {
      pthread_mutex_lock(&p->mutex);
      p->broken = 1;
      pthread_cond_signal(&p->changed);
      pthread_mutex_unlock(&p->mutex);
      break;
    }
    meter_audio(meter_kind,block.data,block.bytes/4,16,s->rate,1,
                s->live ? -1 : prefill,p->target,p->underruns);
    if(s->live && meter_fd>=0) {
#ifdef __APPLE__
      pthread_mutex_lock(&s->qlock);
      int occupied=s->hal->count;
      uint64_t taken=s->hal->taken;
      unsigned shortages=s->hal->shortages;
      pthread_mutex_unlock(&s->qlock);
#else
      int occupied=0;
      uint64_t taken=0;
      unsigned shortages=0;
#endif
      pthread_mutex_lock(&p->mutex);
      double ppm=p->ppm;
      pthread_mutex_unlock(&p->mutex);
      pthread_mutex_lock(&meter_lock);
      meters[meter_kind].aq=occupied*1000/s->rate;
      meters[meter_kind].taken=taken;
      meters[meter_kind].shortages=shortages;
      meters[meter_kind].ppm=ppm;
      pthread_mutex_unlock(&meter_lock);
    }
    pthread_mutex_lock(&lock);
    if (generation == s->ticket) {
      sample_rate = s->rate;
      frames += block.bytes / 4;
    }
    pthread_mutex_unlock(&lock);
  }
  return NULL;
}

static int open_output(Stream *s) {
  if (!device_open(s))
    return 0;
  Playback *p = calloc(1, sizeof(*p));
  if (!p)
    return 0;
  p->stream = s;
  int ms = snow_buffer_ms();
  p->block_frames=s->live ? s->rate/(ms<=50 ? 500 : 250) : 1024;
  int unit=p->block_frames*1000;
  p->threshold=(ms*s->rate+unit-1)/unit;
  p->target=p->threshold*unit/s->rate;
  // A few spare slots absorb normal scheduling bursts once playback begins.
  int spare=s->live ? (40*s->rate+unit-1)/unit : 0;
  p->capacity=p->threshold+spare;
  if(s->live) {
    pthread_mutex_lock(&meter_lock);
    meters[meter_kind].capacityMs=p->capacity*unit/s->rate;
    pthread_mutex_unlock(&meter_lock);
  }
  p->blocks = calloc(p->capacity, sizeof(PcmBlock));
  if (!p->blocks) {
    free(p);
    return 0;
  }
  pthread_mutex_init(&p->mutex, NULL);
  pthread_cond_init(&p->changed, NULL);
  if (pthread_create(&p->thread, NULL, feed_device, p)) {
    pthread_cond_destroy(&p->changed);
    pthread_mutex_destroy(&p->mutex);
    free(p->blocks);
    free(p);
    return 0;
  }
  s->fifo = p;
  fprintf(stderr, "SnowAir: %s buffering, target=%d ms, rate=%d Hz\n", pcm_source, ms,
          s->rate);
  return 1;
}

static int submit(Stream *s) {
  int n = (int)s->used & ~3;
  if (cancelled(s))
    return 0;
  if (!n)
    return 1;
  Playback *p = s->fifo;
  pthread_mutex_lock(&p->mutex);
  if(s->live && p->count==p->capacity) {
    p->queued_bytes-=p->blocks[p->head].bytes;
    p->head=(p->head+1)%p->capacity;
    p->count--;
    pthread_mutex_lock(&meter_lock);
    meters[meter_kind].pcmDrops++;
    pthread_mutex_unlock(&meter_lock);
  }
  while (p->count == p->capacity && !p->broken && !cancelled(s)) {
    // A stopped or paused renderer must be able to cancel a full queue.
    pthread_mutex_unlock(&p->mutex);
    usleep(4000);
    pthread_mutex_lock(&p->mutex);
  }
  if (p->broken || cancelled(s)) {
    pthread_mutex_unlock(&p->mutex);
    return 0;
  }
  PcmBlock *block = &p->blocks[(p->head + p->count) % p->capacity];
  memcpy(block->data, s->pcm, n);
  block->bytes = n;
  p->queued_bytes += n;
  meter_fill(meter_kind,s->rate,p->queued_bytes,p->target,p->underruns);
  p->count++;
  if(s->live) live_clock(p);
  pthread_cond_signal(&p->changed);
  pthread_mutex_unlock(&p->mutex);
  s->used = 0;
  return 1;
}

static int finish_output(Stream *s) {
  Playback *p = s->fifo;
  int ok = 1;
  if (p) {
    pthread_mutex_lock(&p->mutex);
    p->done = 1;
    pthread_cond_signal(&p->changed);
    pthread_mutex_unlock(&p->mutex);
    pthread_join(p->thread, NULL);
    meter_fill(meter_kind,s->rate,0,p->target,p->underruns);
    if(s->live) {
      pthread_mutex_lock(&meter_lock);
      meters[meter_kind].aq=0;
      pthread_mutex_unlock(&meter_lock);
    }
    ok = !p->broken;
    fprintf(stderr, "SnowAir: %s summary underruns=%u\n", !strcmp(pcm_source,"UPnP") ? "DLNA" : pcm_source, p->underruns);
    pthread_cond_destroy(&p->changed);
    pthread_mutex_destroy(&p->mutex);
    free(p->blocks);
    free(p);
  }
  close_output(s);
  return ok;
}
