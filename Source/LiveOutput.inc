// The HAL asks for device-sized slices, independent of UDP packet boundaries.
static int pull_live(LiveOutput *o, unsigned char *dst, int frames) {
  int n=frames<o->count ? frames : o->count;
  int first=n<LIVE_FRAMES-o->head ? n : LIVE_FRAMES-o->head;
  memcpy(dst,o->ring+4*o->head,4*first);
  memcpy(dst+4*first,o->ring,4*(n-first));
  memset(dst+4*n,0,4*(frames-n));
  o->head=(o->head+n)%LIVE_FRAMES;
  o->count-=n;
  o->taken+=n;
  if(n<frames && !o->dry) o->shortages++;
  o->dry=n<frames;
  return n;
}

static void append_live(LiveOutput *o,const unsigned char *src,int frames) {
  int at=(o->head+o->count)%LIVE_FRAMES;
  int first=frames<LIVE_FRAMES-at ? frames : LIVE_FRAMES-at;
  memcpy(o->ring+4*at,src,4*first);
  memcpy(o->ring,src+4*first,4*(frames-first));
  o->count+=frames;
}

#ifdef __APPLE__
static OSStatus live_render(void *ctx,AudioUnitRenderActionFlags *flags,
 const AudioTimeStamp *ts,UInt32 bus,UInt32 frames,AudioBufferList *io) {
  Stream *s=ctx;
  if(!io || io->mNumberBuffers!=1 || !io->mBuffers[0].mData ||
     frames>io->mBuffers[0].mDataByteSize/4) return (OSStatus)-50;
  pthread_mutex_lock(&s->qlock);
  int n=pull_live(s->hal,io->mBuffers[0].mData,frames);
  pthread_mutex_unlock(&s->qlock);
  io->mBuffers[0].mDataByteSize=frames*4;
  if(!n && flags) *flags|=kAudioUnitRenderAction_OutputIsSilence;
  return noErr;
}

static int live_status(OSStatus e,const char *op) {
  if(e) fprintf(stderr,"SnowAir: CoreAudio %s failed (%d)\n",op,(int)e);
  return !e;
}
static int open_live(Stream *s, AudioStreamBasicDescription *fmt) {
  LiveOutput *o=s->hal=calloc(1,sizeof(*o));
  if(!o) return 0;
  const char *uid=getenv("SNOW_UID");
  AudioComponentDescription desc={kAudioUnitType_Output,
    uid && *uid ? kAudioUnitSubType_HALOutput : kAudioUnitSubType_DefaultOutput,
    kAudioUnitManufacturer_Apple,0,0};
  AudioComponent component=AudioComponentFindNext(NULL,&desc);
  if(!component || !live_status(AudioComponentInstanceNew(component,&o->unit),"create")) return 0;
  AudioDeviceID device=0;
  UInt32 size=sizeof device;
  if(uid && *uid) {
    CFStringRef key=CFStringCreateWithCString(NULL,uid,kCFStringEncodingUTF8);
    if(!key) return 0;
    AudioValueTranslation v={&key,sizeof key,&device,sizeof device};
    AudioObjectPropertyAddress a={kAudioHardwarePropertyDeviceForUID,kAudioObjectPropertyScopeGlobal,0};
    UInt32 len=sizeof v;
    OSStatus e=AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,NULL,&len,&v);
    CFRelease(key);
    if(!live_status(e,"device lookup") || !device ||
       !live_status(AudioUnitSetProperty(o->unit,kAudioOutputUnitProperty_CurrentDevice,
        kAudioUnitScope_Global,0,&device,size),"select device")) return 0;
  } else AudioUnitGetProperty(o->unit,kAudioOutputUnitProperty_CurrentDevice,
                               kAudioUnitScope_Global,0,&device,&size);
  AURenderCallbackStruct cb={live_render,s};
  if(!live_status(AudioUnitSetProperty(o->unit,kAudioUnitProperty_SetRenderCallback,
       kAudioUnitScope_Input,0,&cb,sizeof cb),"callback") ||
     !live_status(AudioUnitSetProperty(o->unit,kAudioUnitProperty_StreamFormat,
       kAudioUnitScope_Input,0,fmt,sizeof *fmt),"format") ||
     !live_status(AudioUnitInitialize(o->unit),"initialize")) return 0;
  o->initialized=1;
  AudioObjectPropertyAddress prop={kAudioDevicePropertyBufferFrameSize,kAudioObjectPropertyScopeGlobal,0};
  UInt32 slice=0;
  size=sizeof slice;
  if(AudioObjectGetPropertyData(device,&prop,0,NULL,&size,&slice)) slice=0;
  o->limit=s->rate/60;
  if(slice>0 && slice<=4096 && o->limit<2*slice) o->limit=2*slice;
  fprintf(stderr,"SnowAir: live AudioUnit device=%u slice=%u prefill=%d frames at %d Hz\n",
          (unsigned)device,(unsigned)slice,o->limit,s->rate);
  return 1;
}

static int output_live(Stream *s,unsigned char *pcm,int bytes) {
  LiveOutput *o=s->hal;
  for(int i=0;i<2000 && !cancelled(s);i++) {
    pthread_mutex_lock(&s->qlock);
    if(o->count<o->limit && bytes/4<=LIVE_FRAMES-o->count) {
      append_live(o,pcm,bytes/4);
      int start=!s->started && o->count>=o->limit;
      pthread_mutex_unlock(&s->qlock);
      if(start) {
        if(!live_status(AudioOutputUnitStart(o->unit),"start")) return 0;
        s->started=1;
      }
      return 1;
    }
    pthread_mutex_unlock(&s->qlock);
    usleep(500);
  }
  if(!cancelled(s)) fprintf(stderr,"SnowAir: AudioUnit stalled, no space for PCM\n");
  return 0;
}
static void close_live(Stream *s) {
  LiveOutput *o=s->hal;
  if(o->initialized) {
    if(!s->started && o->count && !cancelled(s))
      s->started=live_status(AudioOutputUnitStart(o->unit),"start tail");
    for(int i=0;i<600 && s->started && !cancelled(s);i++) {
      pthread_mutex_lock(&s->qlock);
      int empty=!o->count;
      pthread_mutex_unlock(&s->qlock);
      if(empty) break;
      usleep(1000);
    }
    if(s->started) AudioOutputUnitStop(o->unit);
    AudioUnitUninitialize(o->unit);
  }
  if(o->unit) AudioComponentInstanceDispose(o->unit);
  fprintf(stderr,"SnowAir: AudioUnit consumed %llu frames, shortages=%u\n",
          (unsigned long long)o->taken,o->shortages);
  free(o);
  s->hal=NULL;
}
#endif
