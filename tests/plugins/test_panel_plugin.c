#include <picaudio/plugin/picaudio_plugin.h>

#include <stdlib.h>
#include <string.h>

typedef struct TestPanelState {
  const PicAudioHostApi *host;
  int active_tab;
  int click_count;
  int shown_count;
  int hidden_count;
} TestPanelState;

static size_t tp_get_panels(PicAudioPluginHandle plugin,
                            PicAudioPanelDescriptor *out_panels,
                            size_t max_panels) {
  (void)plugin;
  if (!out_panels || max_panels == 0) {
    return 1;
  }
  out_panels[0].struct_size = sizeof(PicAudioPanelDescriptor);
  out_panels[0].id = "test_panel";
  out_panels[0].title = "Test Dock Panel";
  out_panels[0].description = "Pure C ABI v2.2 dockable test panel";
  out_panels[0].default_zone_id = "rightSidebar";
  out_panels[0].preferred_refresh_ms = 100; /* Host should clamp to >= 250ms. */
  return 1;
}

static size_t tp_render_panel(PicAudioPluginHandle plugin, const char *panel_id,
                              PicAudioPanelNode *out_nodes, size_t max_nodes) {
  TestPanelState *st = (TestPanelState *)plugin;
  if (!panel_id || strcmp(panel_id, "test_panel") != 0) {
    return 0;
  }
  const size_t total = 6;
  if (!out_nodes || max_nodes == 0) {
    return total;
  }

  memset(out_nodes, 0, sizeof(PicAudioPanelNode) * (max_nodes < total ? max_nodes : total));
  size_t i = 0;

  if (i < max_nodes) {
    out_nodes[i].struct_size = sizeof(PicAudioPanelNode);
    out_nodes[i].type = PICAUDIO_PANEL_NODE_TABS;
    out_nodes[i].parent_index = -1;
    out_nodes[i].id = "main_tabs";
    out_nodes[i].label = "Scans,Booklet";
    out_nodes[i].int_value = st->active_tab;
    ++i;
  }
  if (i < max_nodes) {
    out_nodes[i].struct_size = sizeof(PicAudioPanelNode);
    out_nodes[i].type = PICAUDIO_PANEL_NODE_IMAGE;
    out_nodes[i].parent_index = -1;
    out_nodes[i].flags = PICAUDIO_PANEL_FLAG_FILL | PICAUDIO_PANEL_FLAG_CLICKABLE;
    out_nodes[i].id = "preview_img";
    out_nodes[i].label = "Fallback Artwork";
    out_nodes[i].value = "picaudio://current_artwork";
    ++i;
  }
  if (i < max_nodes) {
    out_nodes[i].struct_size = sizeof(PicAudioPanelNode);
    out_nodes[i].type = PICAUDIO_PANEL_NODE_ROW;
    out_nodes[i].parent_index = -1;
    ++i;
  }
  if (i < max_nodes) {
    out_nodes[i].struct_size = sizeof(PicAudioPanelNode);
    out_nodes[i].type = PICAUDIO_PANEL_NODE_BUTTON;
    out_nodes[i].parent_index = 2;
    out_nodes[i].flags = PICAUDIO_PANEL_FLAG_PRIMARY;
    out_nodes[i].id = "open_file";
    out_nodes[i].label = "Open";
    ++i;
  }
  if (i < max_nodes) {
    out_nodes[i].struct_size = sizeof(PicAudioPanelNode);
    out_nodes[i].type = PICAUDIO_PANEL_NODE_BUTTON;
    out_nodes[i].parent_index = 2;
    out_nodes[i].id = "open_blocked";
    out_nodes[i].label = "Blocked";
    ++i;
  }
  if (i < max_nodes) {
    out_nodes[i].struct_size = sizeof(PicAudioPanelNode);
    out_nodes[i].type = PICAUDIO_PANEL_NODE_TEXT;
    /* Intentionally invalid self/forward parent to verify host acyclic guard. */
    out_nodes[i].parent_index = 99;
    out_nodes[i].flags = PICAUDIO_PANEL_FLAG_MUTED;
    out_nodes[i].label = (st->active_tab == 1) ? "Booklet Tab" : "Scans Tab";
    ++i;
  }
  return i;
}

static void tp_on_panel_event(PicAudioPluginHandle plugin,
                              const PicAudioPanelEvent *evt) {
  TestPanelState *st = (TestPanelState *)plugin;
  if (!st || !evt) {
    return;
  }
  if (evt->type == PICAUDIO_PANEL_EVENT_TAB_CHANGED) {
    st->active_tab = evt->int_value;
    if (st->host && st->host->notify_panel_updated) {
      st->host->notify_panel_updated(st->host->host_context, evt->panel_id);
    }
  } else if (evt->type == PICAUDIO_PANEL_EVENT_CLICK) {
    st->click_count++;
    if (evt->control_id && evt->str_value && st->host &&
        st->host->open_local_path) {
      int ok = st->host->open_local_path(st->host->host_context, evt->str_value);
      if (st->host->set_setting) {
        st->host->set_setting(st->host->host_context, "last_open_ok",
                              ok ? "1" : "0");
      }
    }
  } else if (evt->type == PICAUDIO_PANEL_EVENT_SHOWN) {
    st->shown_count++;
  } else if (evt->type == PICAUDIO_PANEL_EVENT_HIDDEN) {
    st->hidden_count++;
  }
}

static int tp_render_panel_frame(PicAudioPluginHandle plugin,
                                 const char *panel_id, const char *control_id,
                                 uint8_t *out_rgba, uint32_t width,
                                 uint32_t height, uint32_t stride_bytes) {
  (void)plugin;
  (void)control_id;
  if (!panel_id || strcmp(panel_id, "test_panel") != 0 || !out_rgba ||
      width == 0 || height == 0 || stride_bytes < width * 4) {
    return 0;
  }
  for (uint32_t y = 0; y < height; ++y) {
    uint8_t *row = out_rgba + (size_t)y * stride_bytes;
    for (uint32_t x = 0; x < width; ++x) {
      row[x * 4 + 0] = 0x12u;
      row[x * 4 + 1] = 0x34u;
      row[x * 4 + 2] = 0x56u;
      row[x * 4 + 3] = 0xFFu;
    }
  }
  return 1;
}

static const PicAudioPanelVtable kPanelVt = {
    sizeof(PicAudioPanelVtable), tp_get_panels, tp_render_panel,
    tp_on_panel_event, tp_render_panel_frame};

static PicAudioPluginHandle tp_create(const PicAudioHostApi *host) {
  TestPanelState *st = (TestPanelState *)calloc(1, sizeof(TestPanelState));
  if (!st) {
    return NULL;
  }
  st->host = host;
  return st;
}

static void tp_destroy(PicAudioPluginHandle plugin) { free(plugin); }

static const void *tp_get_interface(PicAudioPluginHandle plugin, uint32_t cap) {
  (void)plugin;
  if (cap == PICAUDIO_CAP_PANEL) {
    return &kPanelVt;
  }
  return NULL;
}

static const PicAudioPluginDescriptor kDesc = {
    sizeof(PicAudioPluginDescriptor),
    PICAUDIO_PLUGIN_API_VERSION,
    {sizeof(PicAudioPluginInfo), "com.test.panel", "Test Panel Plugin", "1.0.0",
     "Test Author", "Pure C ABI v2.2 dockable panel test plugin",
     PICAUDIO_PLUGIN_API_VERSION, PICAUDIO_CAP_PANEL},
    tp_create,
    tp_destroy,
    NULL,
    NULL,
    tp_get_interface};

PICAUDIO_PLUGIN_EXPORT const PicAudioPluginDescriptor *
picaudio_plugin_entry(void) {
  return &kDesc;
}
