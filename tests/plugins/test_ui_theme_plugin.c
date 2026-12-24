/**
 * @file test_ui_theme_plugin.c
 * @brief Pure-C test plugin exercising UI popup window, custom actions, and theme overrides.
 */

#include <picaudio/plugin/picaudio_plugin.h>
#include <stdlib.h>
#include <string.h>

typedef struct UiThemeState {
  const PicAudioHostApi *host;
  int window_visible;
  int action_triggered;
} UiThemeState;

static size_t get_theme_overrides(PicAudioPluginHandle h,
                                  PicAudioColorToken *out_tokens,
                                  size_t max_tokens) {
  (void)h;
  if (!out_tokens || max_tokens < 1)
    return 0;
  out_tokens[0].key = "accent";
  out_tokens[0].hex_color = "#ff00aa";
  return 1;
}

static void on_base_theme_changed(PicAudioPluginHandle h, const char *theme_id) {
  UiThemeState *s = (UiThemeState *)h;
  if (s && s->host && s->host->set_setting && theme_id) {
    s->host->set_setting(s->host->host_context, "last_base_theme", theme_id);
  }
}

static size_t get_custom_actions(PicAudioPluginHandle h,
                                 PicAudioCustomAction *out_actions,
                                 size_t max_actions) {
  (void)h;
  if (!out_actions || max_actions == 0) {
    return 1;
  }
  out_actions[0].struct_size = sizeof(PicAudioCustomAction);
  out_actions[0].id = "ping";
  out_actions[0].label = "Ping Host";
  out_actions[0].tooltip = "Trigger toast via Host API";
  out_actions[0].icon_name = "settings";
  out_actions[0].is_primary = 1;
  return 1;
}

static int trigger_action(PicAudioPluginHandle h, const char *action_id) {
  UiThemeState *s = (UiThemeState *)h;
  if (!s || !action_id)
    return 0;
  if (strcmp(action_id, "ping") == 0) {
    s->action_triggered = 1;
    if (s->host && s->host->show_toast) {
      s->host->show_toast(s->host->host_context, "pong", "info");
    }
    return 1;
  }
  return 0;
}

static int has_window(PicAudioPluginHandle h) {
  (void)h;
  return 1;
}

static int show_window(PicAudioPluginHandle h) {
  UiThemeState *s = (UiThemeState *)h;
  if (!s)
    return 0;
  s->window_visible = 1;
  return 1;
}

static int hide_window(PicAudioPluginHandle h) {
  UiThemeState *s = (UiThemeState *)h;
  if (!s)
    return 0;
  s->window_visible = 0;
  return 1;
}

static int is_window_visible(PicAudioPluginHandle h) {
  UiThemeState *s = (UiThemeState *)h;
  return s ? s->window_visible : 0;
}

static const PicAudioThemeVtable kThemeVt = {
    sizeof(PicAudioThemeVtable), get_theme_overrides, on_base_theme_changed};
static const PicAudioUiVtable kUiVt = {
    sizeof(PicAudioUiVtable), get_custom_actions, trigger_action, has_window,
    show_window,              hide_window,        is_window_visible};

static PicAudioPluginHandle create_fn(const PicAudioHostApi *host) {
  UiThemeState *s = (UiThemeState *)calloc(1, sizeof(UiThemeState));
  if (!s)
    return NULL;
  s->host = host;
  return s;
}

static void destroy_fn(PicAudioPluginHandle h) { free(h); }

static const void *get_if(PicAudioPluginHandle h, uint32_t cap) {
  (void)h;
  if (cap == PICAUDIO_CAP_THEME)
    return &kThemeVt;
  if (cap == PICAUDIO_CAP_UI)
    return &kUiVt;
  return NULL;
}

static const PicAudioPluginDescriptor kDesc = {
    sizeof(PicAudioPluginDescriptor),
    PICAUDIO_PLUGIN_API_VERSION,
    {sizeof(PicAudioPluginInfo), "com.test.ui_theme", "Test UI & Theme Plugin",
     "1.0.0", "PicAudio Tests",
     "Pure C popup window and dynamic theme test plugin.",
     PICAUDIO_PLUGIN_API_VERSION, PICAUDIO_CAP_UI | PICAUDIO_CAP_THEME},
    create_fn,
    destroy_fn,
    NULL,
    NULL,
    get_if};

PICAUDIO_PLUGIN_EXPORT const PicAudioPluginDescriptor *picaudio_plugin_entry(
    void) {
  return &kDesc;
}
