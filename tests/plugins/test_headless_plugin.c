/**
 * @file test_headless_plugin.c
 * @brief Pure-C test plugin exercising headless C ABI v2 capabilities.
 */

#include <picaudio/plugin/picaudio_plugin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct HeadlessState {
  const PicAudioHostApi *host;
  uint32_t track_started_count;
  uint32_t scrobble_count;
  uint32_t indexed_count;
  size_t last_scan_total;
  char last_track_title[128];
} HeadlessState;

typedef struct TestDspInst {
  uint32_t sample_rate;
  uint32_t channels;
  float gain;
} TestDspInst;

typedef struct TestCodecStream {
  size_t frames_remaining;
  uint32_t sample_rate;
  uint32_t channels;
} TestCodecStream;

static void on_track_started(PicAudioPluginHandle h,
                             const PicAudioTrackInfo *track) {
  HeadlessState *s = (HeadlessState *)h;
  if (!s || !track)
    return;
  s->track_started_count++;
  if (track->title) {
    snprintf(s->last_track_title, sizeof(s->last_track_title), "%s",
             track->title);
  }
  if (s->host && s->host->set_setting) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%u", s->track_started_count);
    s->host->set_setting(s->host->host_context, "started_count", buf);
  }
}

static void on_playback_state_changed(PicAudioPluginHandle h,
                                      PicAudioPlaybackState st) {
  (void)h;
  (void)st;
}

static void on_position_changed(PicAudioPluginHandle h, uint64_t pos,
                                uint64_t dur) {
  (void)h;
  (void)pos;
  (void)dur;
}

static void on_track_seeked(PicAudioPluginHandle h, uint64_t pos) {
  HeadlessState *s = (HeadlessState *)h;
  if (s && s->host && s->host->set_setting) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%llu", (unsigned long long)pos);
    s->host->set_setting(s->host->host_context, "last_seek_ms", buf);
  }
}

static size_t fetch_lyrics(PicAudioPluginHandle h,
                           const PicAudioTrackInfo *track, char *out_buf,
                           size_t max_len) {
  (void)h;
  if (!out_buf || max_len == 0 || !track || !track->title)
    return 0;
  int written =
      snprintf(out_buf, max_len, "[00:00.00] %s - %s\n[00:05.00] Album: %s",
               track->artist ? track->artist : "Unknown", track->title,
               track->album ? track->album : "Unknown");
  return (written > 0 && (size_t)written < max_len) ? (size_t)written : 0;
}

static void on_now_playing(PicAudioPluginHandle h,
                           const PicAudioTrackInfo *track) {
  (void)h;
  (void)track;
}

static void on_track_scrobbled(PicAudioPluginHandle h,
                               const PicAudioTrackInfo *track, uint64_t ts) {
  HeadlessState *s = (HeadlessState *)h;
  if (!s || !track)
    return;
  s->scrobble_count++;
  if (s->host && s->host->set_setting) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%u@%llu", s->scrobble_count,
             (unsigned long long)ts);
    s->host->set_setting(s->host->host_context, "last_scrobble", buf);
  }
}

static int enrich_metadata(PicAudioPluginHandle h,
                           const PicAudioTrackInfo *in_track,
                           PicAudioMetadataOutput *out_meta) {
  (void)h;
  if (!in_track || !out_meta)
    return 0;
  memset(out_meta, 0, sizeof(*out_meta));
  out_meta->struct_size = sizeof(*out_meta);
  snprintf(out_meta->genre, sizeof(out_meta->genre), "Enriched Test Genre");
  out_meta->year = 2026;
  return 1;
}

static void on_track_indexed(PicAudioPluginHandle h,
                             const PicAudioTrackInfo *track) {
  HeadlessState *s = (HeadlessState *)h;
  (void)track;
  if (s)
    s->indexed_count++;
}

static void on_scan_completed(PicAudioPluginHandle h, size_t total) {
  HeadlessState *s = (HeadlessState *)h;
  if (!s)
    return;
  s->last_scan_total = total;
  if (s->host && s->host->set_setting) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%zu", total);
    s->host->set_setting(s->host->host_context, "last_scan_total", buf);
  }
}

static PicAudioDspInstance dsp_create(PicAudioPluginHandle h) {
  (void)h;
  TestDspInst *d = (TestDspInst *)calloc(1, sizeof(TestDspInst));
  if (d) {
    d->gain = 0.5f;
  }
  return d;
}

static void dsp_destroy(PicAudioPluginHandle h, PicAudioDspInstance inst) {
  (void)h;
  free(inst);
}

static void dsp_prepare(PicAudioDspInstance inst, uint32_t sr, uint32_t ch) {
  TestDspInst *d = (TestDspInst *)inst;
  if (d) {
    d->sample_rate = sr;
    d->channels = ch;
  }
}

static void dsp_reset(PicAudioDspInstance inst) { (void)inst; }

static void dsp_process(PicAudioDspInstance inst, float *samples, size_t frames,
                        uint32_t sr, uint32_t ch) {
  TestDspInst *d = (TestDspInst *)inst;
  (void)sr;
  if (!d || !samples)
    return;
  size_t total = frames * ch;
  for (size_t i = 0; i < total; ++i) {
    samples[i] *= d->gain;
  }
}

static int32_t dsp_latency(PicAudioDspInstance inst) {
  (void)inst;
  return 0;
}

static const char *codec_exts(PicAudioPluginHandle h) {
  (void)h;
  return "tpa";
}

static int codec_probe(PicAudioPluginHandle h, const char *path,
                       PicAudioMetadataOutput *out_meta) {
  (void)h;
  (void)path;
  if (!out_meta)
    return 0;
  memset(out_meta, 0, sizeof(*out_meta));
  out_meta->struct_size = sizeof(*out_meta);
  snprintf(out_meta->title, sizeof(out_meta->title), "Test Plugin Codec Track");
  snprintf(out_meta->codec, sizeof(out_meta->codec), "TPA");
  out_meta->sample_rate = 48000;
  out_meta->channels = 2;
  out_meta->duration_ms = 1000;
  return 1;
}

static PicAudioCodecStream codec_open(PicAudioPluginHandle h, const char *path,
                                      PicAudioAudioFormat *out_fmt) {
  (void)h;
  (void)path;
  TestCodecStream *st = (TestCodecStream *)calloc(1, sizeof(TestCodecStream));
  if (!st)
    return NULL;
  st->sample_rate = 48000;
  st->channels = 2;
  st->frames_remaining = 48000;
  if (out_fmt) {
    memset(out_fmt, 0, sizeof(*out_fmt));
    out_fmt->struct_size = sizeof(*out_fmt);
    out_fmt->sample_rate = 48000;
    out_fmt->channels = 2;
    out_fmt->bit_depth = 32;
    out_fmt->duration_ms = 1000;
    out_fmt->seekable = 1;
    snprintf(out_fmt->codec_name, sizeof(out_fmt->codec_name), "TPA");
  }
  return st;
}

static void codec_close(PicAudioPluginHandle h, PicAudioCodecStream st) {
  (void)h;
  free(st);
}

static PicAudioCodecReadStatus codec_read(PicAudioPluginHandle h,
                                          PicAudioCodecStream stream,
                                          float *out_pcm, size_t max_frames,
                                          size_t *out_frames) {
  (void)h;
  TestCodecStream *st = (TestCodecStream *)stream;
  if (!st || !out_pcm || !out_frames)
    return PICAUDIO_CODEC_ERROR;
  if (st->frames_remaining == 0) {
    *out_frames = 0;
    return PICAUDIO_CODEC_EOF;
  }
  size_t n = max_frames < st->frames_remaining ? max_frames : st->frames_remaining;
  memset(out_pcm, 0, n * st->channels * sizeof(float));
  st->frames_remaining -= n;
  *out_frames = n;
  return PICAUDIO_CODEC_OK;
}

static int codec_seek(PicAudioPluginHandle h, PicAudioCodecStream stream,
                      uint64_t pos_ms) {
  (void)h;
  TestCodecStream *st = (TestCodecStream *)stream;
  if (!st || pos_ms > 1000)
    return 0;
  st->frames_remaining = (size_t)((1000 - pos_ms) * 48);
  return 1;
}

static const PicAudioPlaybackEventsVtable kPlaybackVt = {
    sizeof(PicAudioPlaybackEventsVtable), on_track_started,
    on_playback_state_changed, on_position_changed, on_track_seeked};
static const PicAudioLyricsVtable kLyricsVt = {sizeof(PicAudioLyricsVtable),
                                               fetch_lyrics};
static const PicAudioScrobblerVtable kScrobbleVt = {
    sizeof(PicAudioScrobblerVtable), on_now_playing, on_track_scrobbled};
static const PicAudioMetadataVtable kMetaVt = {sizeof(PicAudioMetadataVtable),
                                               enrich_metadata};
static const PicAudioLibraryEventsVtable kLibVt = {
    sizeof(PicAudioLibraryEventsVtable), on_track_indexed, on_scan_completed};
static const PicAudioDspVtable kDspVt = {
    sizeof(PicAudioDspVtable),
    "com.test.headless.gain",
    "Test Gain DSP",
    dsp_create,
    dsp_destroy,
    dsp_prepare,
    dsp_reset,
    dsp_process,
    dsp_latency};
static const PicAudioCodecVtable kCodecVt = {
    sizeof(PicAudioCodecVtable), "TestTPA", codec_exts, codec_probe,
    codec_open,                  codec_close, codec_read, codec_seek};

static PicAudioPluginHandle create_fn(const PicAudioHostApi *host) {
  HeadlessState *s = (HeadlessState *)calloc(1, sizeof(HeadlessState));
  if (!s)
    return NULL;
  s->host = host;
  if (host && host->log) {
    host->log(host->host_context, PICAUDIO_LOG_INFO, "headless plugin created");
  }
  return s;
}

static void destroy_fn(PicAudioPluginHandle h) { free(h); }

static const void *get_if(PicAudioPluginHandle h, uint32_t cap) {
  (void)h;
  switch (cap) {
  case PICAUDIO_CAP_PLAYBACK_EVENTS:
    return &kPlaybackVt;
  case PICAUDIO_CAP_LYRICS:
    return &kLyricsVt;
  case PICAUDIO_CAP_SCROBBLER:
    return &kScrobbleVt;
  case PICAUDIO_CAP_METADATA_ENRICHER:
    return &kMetaVt;
  case PICAUDIO_CAP_LIBRARY_EVENTS:
    return &kLibVt;
  case PICAUDIO_CAP_DSP:
    return &kDspVt;
  case PICAUDIO_CAP_CODEC:
    return &kCodecVt;
  default:
    return NULL;
  }
}

static const PicAudioPluginDescriptor kDesc = {
    sizeof(PicAudioPluginDescriptor),
    PICAUDIO_PLUGIN_API_VERSION,
    {sizeof(PicAudioPluginInfo), "com.test.headless", "Test Headless Plugin",
     "1.0.0", "PicAudio Tests", "Pure C headless capability test plugin.",
     PICAUDIO_PLUGIN_API_VERSION,
     PICAUDIO_CAP_PLAYBACK_EVENTS | PICAUDIO_CAP_LYRICS |
         PICAUDIO_CAP_SCROBBLER | PICAUDIO_CAP_METADATA_ENRICHER |
         PICAUDIO_CAP_LIBRARY_EVENTS | PICAUDIO_CAP_DSP | PICAUDIO_CAP_CODEC},
    create_fn,
    destroy_fn,
    NULL,
    NULL,
    get_if};

PICAUDIO_PLUGIN_EXPORT const PicAudioPluginDescriptor *picaudio_plugin_entry(
    void) {
  return &kDesc;
}
