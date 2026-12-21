#ifndef SNOW_METER_H
#define SNOW_METER_H
#include <stdint.h>
#include <fcntl.h>
typedef struct {
  double time, rx, pcm, gap, peak[2], power[2], cpu, system;
  uint64_t packets, bytes, missing, late, retry, bad, gaps, rails, samples;
  int kind, rate, bits, queue, target, input, channels;
  double udpAge, udpPeak, waitPeak;
  uint64_t completed, waits, concealed, outputErrors;
  uint64_t stalePackets, trimmedBlocks;
  int fastUDP, stamped, aqMs, startMs;
  uint64_t clips[2], spikes[2];
  unsigned warning;
  char peer[48];
} SnowMeter;
enum { SnowAirPlay=1, SnowHTTP, SnowScream, SnowVBAN };
void meter_probe(int kind,int out,const void *pcm,int frames,int width,int channels,int bigEndian,double gain);
void meter_start(void);
void meter_receive(int kind,int bytes,int bits,int channels,const char *peer,
                   unsigned missed,unsigned late,unsigned bad);
void meter_audio(int kind,const void *data,int frames,int bits,int rate,
                 double gain,int queued,int target,unsigned gaps);
void meter_rtp(uint64_t missing,uint64_t late,uint64_t retries);
#endif
