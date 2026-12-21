/**
 * @file sample_plugin.c
 * @brief Minimal pure-C headless plugin template using the PicAudio C ABI v2.
 *
 * Demonstrates a no-UI playback reporter/scrobbler plugin that uses scoped
 * host logging and persistent settings without requiring any GUI toolkit.
 */

#include <picaudio/plugin/picaudio_plugin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct SamplePluginState {
  const PicAudioHostApi *host;
  uint64_t plays_count;
} SamplePluginState;

static void on_track_started(PicAudioPluginHandle handle,
                             const PicAudioTrackInfo *track) {
  SamplePluginState *state = (SamplePluginState *)handle;
  if (!state || !state->host || !track) {
    return;
  }

  char msg[512];
  snprintf(msg, sizeof(msg), "Now playing: %s - %s",
           track->artist ? track->artist : "Unknown",
           track->title ? track->title : "Untitled");
  if (state->host->log) {
    state->host->log(state->host->host_context, PICAUDIO_LOG_INFO, msg);
  }
}

static void on_playback_state_changed(PicAudioPluginHandle handle,
                                      PicAudioPlaybackState play_state) {
  (void)handle;
  (void)play_state;
}

static void on_track_scrobbled(PicAudioPluginHandle handle,
                               const PicAudioTrackInfo *track,
                               uint64_t timestamp_unix_sec) {
  SamplePluginState *state = (SamplePluginState *)handle;
  if (!state || !state->host || !track) {
    return;
  }

  state->plays_count++;
  char count_buf[32];
  snprintf(count_buf, sizeof(count_buf), "%llu",
           (unsigned long long)state->plays_count);
  if (state->host->set_setting) {
    state->host->set_setting(state->host->host_context, "plays_count",
                             count_buf);
  }

  char msg[512];
  snprintf(msg, sizeof(msg), "Scrobbled (%llu): %s - %s",
           (unsigned long long)timestamp_unix_sec,
           track->artist ? track->artist : "Unknown",
           track->title ? track->title : "Untitled");
  if (state->host->log) {
    state->host->log(state->host->host_context, PICAUDIO_LOG_INFO, msg);
  }
}

static const PicAudioPlaybackEventsVtable kPlaybackVtable = {
    sizeof(PicAudioPlaybackEventsVtable), on_track_started,
    on_playback_state_changed, NULL, NULL};

static const PicAudioScrobblerVtable kScrobblerVtable = {
    sizeof(PicAudioScrobblerVtable), NULL, on_track_scrobbled};

static PicAudioPluginHandle plugin_create(const PicAudioHostApi *host) {
  SamplePluginState *state =
      (SamplePluginState *)calloc(1, sizeof(SamplePluginState));
  if (!state) {
    return NULL;
  }
  state->host = host;

  if (host && host->get_setting) {
    char buf[32];
    if (host->get_setting(host->host_context, "plays_count", buf,
                          sizeof(buf)) > 0) {
      state->plays_count = strtoull(buf, NULL, 10);
    }
  }
  return state;
}

static void plugin_destroy(PicAudioPluginHandle handle) { free(handle); }

static const void *plugin_get_interface(PicAudioPluginHandle handle,
                                        uint32_t capability) {
  (void)handle;
  if (capability == PICAUDIO_CAP_PLAYBACK_EVENTS) {
    return &kPlaybackVtable;
  }
  if (capability == PICAUDIO_CAP_SCROBBLER) {
    return &kScrobblerVtable;
  }
  return NULL;
}

static const PicAudioPluginDescriptor kDescriptor = {
    sizeof(PicAudioPluginDescriptor),
    PICAUDIO_PLUGIN_API_VERSION,
    {sizeof(PicAudioPluginInfo), "com.example.sample_reporter",
     "Sample Playback Reporter", "1.0.0", "Third-Party Developer",
     "Minimal pure-C headless plugin demonstrating playback events, "
     "scrobbling, and persistent host settings.",
     PICAUDIO_PLUGIN_API_VERSION,
     PICAUDIO_CAP_PLAYBACK_EVENTS | PICAUDIO_CAP_SCROBBLER},
    plugin_create,
    plugin_destroy,
    NULL,
    NULL,
    plugin_get_interface};

PICAUDIO_PLUGIN_EXPORT const PicAudioPluginDescriptor *picaudio_plugin_entry(
    void) {
  return &kDescriptor;
}
