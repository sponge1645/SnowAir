#ifndef SNOW_BUFFER_H
#define SNOW_BUFFER_H
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline int snow_preset(int mode) {
  static const int values[] = {150, 350, 550, 1500, 30};
  return values[mode >= 0 && mode < 5 ? mode : 1];
}
static inline int snow_buffer_ms(void) {
  const char *profile = getenv("SNOW_PROFILE"), *size = getenv("SNOW_BUFFER");
  int ms = size ? atoi(size) : 0;
  if(ms<10 || ms>3000) ms=snow_preset(profile ? atoi(profile) : 1);
  const char *channel=getenv("SNOW_CHANNELS");
  int live=channel && (!strcmp(channel,"scream") || !strcmp(channel,"vban"));
  return !live && ms<100 ? 100 : ms;
}
// Give producers a modest boost without requesting FIFO/real-time scheduling.
// Do not change the priority of threads owned by CoreAudio.
static inline void snow_audio_priority(const char *name) {
#ifdef __APPLE__
  int policy;
  struct sched_param param;
  int err = pthread_getschedparam(pthread_self(), &policy, &param);
  if (!err && policy == SCHED_OTHER && param.sched_priority < 37) {
    param.sched_priority = 37;
    err = pthread_setschedparam(pthread_self(), policy, &param);
  }
  if (err)
    fprintf(stderr, "SnowAir: %s using default priority (%d)\n", name, err);
#else
  (void)name;
#endif
}
#endif
