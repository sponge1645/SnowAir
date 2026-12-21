// The menu launches one worker. In DLNA-only mode Shairport never starts,
// so no RAOP service is registered and no RTSP port is reserved.
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern int snow_receiver_main(int argc, char **argv);
extern int snow_upnp(void);
extern int snow_udp(int vban);

static volatile sig_atomic_t quit_dlna;
static void stop_dlna(int sig) { quit_dlna = 1; }

static int run_receiver(int argc, char **argv) {
  const char *mode = getenv("SNOW_CHANNELS");
  // The local tone uses Shairport's CoreAudio setup and exits before RTSP.
  if (getenv("SNOW_TEST") || (mode && !strcmp(mode, "airplay")))
    return snow_receiver_main(argc, argv);

  if (mode && (!strcmp(mode,"scream") || !strcmp(mode,"vban")))
    return snow_udp(!strcmp(mode,"vban"));

  // Do not take DLNA down when the selected AirPlay adapter is absent.
  struct in_addr ip;
  if (mode && !strcmp(mode,"both") && snow_address("SNOW_IF_AIRPLAY",&ip)){
    fprintf(stderr,"SnowAir: AirPlay unavailable (interface)\n");
    mode="dlna";
  }
  if (mode && !strcmp(mode, "dlna")) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, stop_dlna);
    signal(SIGINT, stop_dlna);
    if (!snow_upnp())
      return EXIT_FAILURE;
    while (!quit_dlna)
      usleep(100000);
    // Normal process exit runs the SSDP byebye handler outside the signal.
    return EXIT_SUCCESS;
  }

  snow_upnp(); // Keep AirPlay available if the SSDP port is busy.
  return snow_receiver_main(argc, argv);
}
