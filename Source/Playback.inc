// A bounded queue between the potentially blocking HTTP decoder and the
// device feeder. Only the latter touches AudioQueue and applies volume.
// Each block holds up to 1024 stereo frames, except the last block of a file.
typedef struct {
  pthread_t thread;
  pthread_mutex_t mutex;
  pthread_cond_t changed;
  PcmBlock *blocks;
  Stream *stream;
  int count, capacity, head, done, broken, queued_bytes;
  int blockFrames, threshold, capacityMs;
  unsigned underruns;
} Playback;

static int meter_kind=SnowHTTP;
static const char *pcm_source = "UPnP";
static int device_empty(Stream *s) {
#ifdef __APPLE__
  pthread_mutex_lock(&s->qlock);
  int empty = s->available == 4;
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
        meter_fill(meter_kind,s->rate,0,p->capacityMs,p->underruns);
        pthread_mutex_unlock(&p->mutex);
#ifdef __APPLE__
        if (s->started && AudioQueuePause(s->queue) == noErr)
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
          usleep(s->fastUDP ? 1000 : 4000);
      }
      continue;
    }
    PcmBlock block = p->blocks[p->head];
    p->head = (p->head + 1) % p->capacity;
    int prefill = (int)((int64_t)p->queued_bytes * 250 / s->rate);
    p->queued_bytes -= block.bytes;
    p->count--;
    pthread_cond_signal(&p->changed);
    pthread_mutex_unlock(&p->mutex);
    if (waiting) {
      fprintf(stderr,
              "SnowAir: %s playing PCM %d Hz, prefill=%d ms, underruns=%u\n",
              pcm_source, s->rate, prefill, p->underruns);
      waiting = 0;
    }
    resumed = 0;
    if(meter_kind==SnowHTTP) meter_probe(SnowHTTP,0,block.data,block.bytes/4,2,2,s->raw,1);
    for (int i = 0; i < block.bytes; i += 2) {
      int16_t val =
          (int16_t)(block.data[i + s->raw] | block.data[i + 1 - s->raw] << 8);
      val = (int16_t)(val * scale / 10000);
      memcpy(block.data + i, &val, 2);
    }
    meter_audio(meter_kind,block.data,block.bytes/4,16,s->rate,1,
                prefill,p->capacityMs,p->underruns);
    if (!output(s, block.data, block.bytes)) {
      if(meter_fd>=0 && !cancelled(s)){
        pthread_mutex_lock(&meter_lock);
        meters[meter_kind].outputErrors++;
        pthread_mutex_unlock(&meter_lock);
      }
      pthread_mutex_lock(&p->mutex);
      p->broken = 1;
      pthread_cond_signal(&p->changed);
      pthread_mutex_unlock(&p->mutex);
      break;
    }
#ifdef __APPLE__
    if(meter_fd>=0){
      pthread_mutex_lock(&s->qlock);
      uint64_t doneFrames=s->returnedFrames;
      pthread_mutex_unlock(&s->qlock);
      pthread_mutex_lock(&meter_lock);
      meters[meter_kind].completed=doneFrames;
      meters[meter_kind].aqMs=(s->submittedFrames-doneFrames)*1000/s->rate;
      pthread_mutex_unlock(&meter_lock);
    }
#endif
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
  // Fast UDP starts with six ~4 ms blocks. Spare space absorbs bursts
  // without increasing prefill. Ordinary playback retains the 1024-frame FIFO.
  int ms = s->fastUDP ? 24 : snow_buffer_ms();
  p->blockFrames=s->fastUDP ? (s->rate+125)/250 : 1024;
  p->threshold=s->fastUDP ? 6 : (int)(((int64_t)ms*s->rate+1023999)/1024000);
  p->capacity=s->fastUDP ? 12 : p->threshold;
  p->capacityMs=(int64_t)p->capacity*p->blockFrames*1000/s->rate;
  if(meter_fd>=0){
    pthread_mutex_lock(&meter_lock);
    meters[meter_kind].fastUDP=s->fastUDP;
    meters[meter_kind].startMs=ms;
    meters[meter_kind].completed=meters[meter_kind].aqMs=0;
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
  // A blocked producer leaves the newest sound waiting in the kernel.
  // Only in fast mode, catch up at whole block boundaries instead.
  if(s->fastUDP && p->count==p->capacity){
    int removed=p->count-p->threshold;
    while(p->count>p->threshold){
      p->queued_bytes-=p->blocks[p->head].bytes;
      p->head=(p->head+1)%p->capacity;
      p->count--;
    }
    if(meter_fd>=0){
      pthread_mutex_lock(&meter_lock);
      meters[meter_kind].trimmedBlocks+=removed;
      pthread_mutex_unlock(&meter_lock);
    }
  }
  double since=0;
  while (p->count == p->capacity && !p->broken && !cancelled(s)) {
    if(meter_fd>=0 && !since) since=meter_now();
    // A stopped or paused renderer must be able to cancel a full queue.
    pthread_mutex_unlock(&p->mutex);
    usleep(4000);
    pthread_mutex_lock(&p->mutex);
  }
  if(since) meter_wait(meter_kind,(meter_now()-since)*1000);
  if (p->broken || cancelled(s)) {
    pthread_mutex_unlock(&p->mutex);
    return 0;
  }
  PcmBlock *block = &p->blocks[(p->head + p->count) % p->capacity];
  memcpy(block->data, s->pcm, n);
  block->bytes = n;
  p->queued_bytes += n;
  meter_fill(meter_kind,s->rate,p->queued_bytes,p->capacityMs,p->underruns);
  p->count++;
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
    meter_fill(meter_kind,s->rate,0,p->capacityMs,p->underruns);
    ok = !p->broken;
    fprintf(stderr, "SnowAir: %s summary underruns=%u\n", !strcmp(pcm_source,"UPnP") ? "DLNA" : pcm_source, p->underruns);
    pthread_cond_destroy(&p->changed);
    pthread_mutex_destroy(&p->mutex);
    free(p->blocks);
    free(p);
  }
  close_output(s);
#ifdef __APPLE__
  if(meter_fd>=0){
    pthread_mutex_lock(&meter_lock);
    meters[meter_kind].completed=s->returnedFrames;
    meters[meter_kind].aqMs=0;
    pthread_mutex_unlock(&meter_lock);
  }
#endif
  return ok;
}
