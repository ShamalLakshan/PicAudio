/**
 * @file picaudio_plugin.h
 * @brief Compiler-agnostic C ABI v2 contract for third-party PicAudio plugins.
 *
 * Plugins are shared libraries (.so / .dll / .dylib) exporting a single C
 * symbol named "picaudio_plugin_entry" that returns a pointer to a static
 * PicAudioPluginDescriptor. No C++ types, vtables, STL containers, or
 * exceptions cross this boundary.
 */

#ifndef PICAUDIO_PLUGIN_H
#define PICAUDIO_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) || defined(__CYGWIN__)
#if defined(PICAUDIO_PLUGIN_BUILD)
#define PICAUDIO_PLUGIN_EXPORT __declspec(dllexport)
#else
#define PICAUDIO_PLUGIN_EXPORT __declspec(dllimport)
#endif
#else
#define PICAUDIO_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

#define PICAUDIO_PLUGIN_API_VERSION_MAJOR 2
#define PICAUDIO_PLUGIN_API_VERSION_MINOR 2
#define PICAUDIO_PLUGIN_API_VERSION_PATCH 0

#define PICAUDIO_PLUGIN_API_VERSION                                            \
  (((uint32_t)PICAUDIO_PLUGIN_API_VERSION_MAJOR << 16) |                       \
   ((uint32_t)PICAUDIO_PLUGIN_API_VERSION_MINOR << 8) |                        \
   ((uint32_t)PICAUDIO_PLUGIN_API_VERSION_PATCH))

#define PICAUDIO_PLUGIN_ENTRY_SYMBOL "picaudio_plugin_entry"

/** @brief Bitmask flags advertising capabilities implemented by a plugin. */
typedef uint32_t PicAudioCapabilities;

enum PicAudioCapabilityFlag {
  PICAUDIO_CAP_NONE = 0u,
  PICAUDIO_CAP_PLAYBACK_EVENTS = 1u << 0, /**< Track & transport events. */
  PICAUDIO_CAP_LYRICS = 1u << 1,          /**< Lyrics provider. */
  PICAUDIO_CAP_SCROBBLER = 1u << 2,       /**< Now-playing & scrobbling. */
  PICAUDIO_CAP_METADATA_ENRICHER = 1u << 3, /**< Tag & metadata enrichment. */
  PICAUDIO_CAP_LIBRARY_EVENTS = 1u << 4,  /**< Library scan/index events. */
  PICAUDIO_CAP_DSP = 1u << 5,             /**< Real-time PCM DSP effect. */
  PICAUDIO_CAP_VISUALIZER = 1u << 6,      /**< Custom spectrum visualizer. */
  PICAUDIO_CAP_THEME = 1u << 7,           /**< Dynamic color token overrides. */
  PICAUDIO_CAP_UI = 1u << 8,              /**< Popup window & custom actions. */
  PICAUDIO_CAP_CODEC = 1u << 9,           /**< Audio decoder / metadata codec. */
  PICAUDIO_CAP_SETTINGS = 1u << 10,       /**< Declarative host-rendered settings. */
  PICAUDIO_CAP_PANEL = 1u << 11           /**< Host-rendered dockable UI panels. */
};

/** @brief Repeat modes reported/accepted by host playback mode calls. */
enum PicAudioRepeatModeValue {
  PICAUDIO_REPEAT_NONE = 0u,
  PICAUDIO_REPEAT_ALL = 1u,
  PICAUDIO_REPEAT_ONE = 2u
};

/** @brief Shuffle modes reported/accepted by host playback mode calls. */
enum PicAudioShuffleModeValue {
  PICAUDIO_SHUFFLE_OFF = 0u,
  PICAUDIO_SHUFFLE_TRACK = 1u,
  PICAUDIO_SHUFFLE_ALBUM = 2u
};

/** @brief Field types for declarative plugin settings. */
typedef uint32_t PicAudioSettingType;

enum PicAudioSettingTypeValue {
  PICAUDIO_SETTING_STRING = 0u,
  PICAUDIO_SETTING_SECRET = 1u,  /**< Masked password/token input. */
  PICAUDIO_SETTING_BOOL = 2u,    /**< Stored as "true" or "false". */
  PICAUDIO_SETTING_INT = 3u,     /**< Integer clamped to [min_val, max_val]. */
  PICAUDIO_SETTING_ENUM = 4u,    /**< Comma-separated options in options_csv. */
  PICAUDIO_SETTING_READONLY = 5u /**< Non-editable status line. */
};

/** @brief Playback transport states reported to plugins. */
typedef uint32_t PicAudioPlaybackState;

enum PicAudioPlaybackStateValue {
  PICAUDIO_STATE_STOPPED = 0u,
  PICAUDIO_STATE_PLAYING = 1u,
  PICAUDIO_STATE_PAUSED = 2u
};

/** @brief Transport commands accepted by host->control_playback. */
typedef uint32_t PicAudioPlaybackCommand;

enum PicAudioPlaybackCommandValue {
  PICAUDIO_CMD_PLAY = 0u,
  PICAUDIO_CMD_PAUSE = 1u,
  PICAUDIO_CMD_TOGGLE_PLAY_PAUSE = 2u,
  PICAUDIO_CMD_STOP = 3u,
  PICAUDIO_CMD_NEXT = 4u,
  PICAUDIO_CMD_PREVIOUS = 5u,
  PICAUDIO_CMD_SEEK = 6u /**< arg_ms specifies target position in ms. */
};

/** @brief Log severity levels for host->log. */
typedef uint32_t PicAudioLogLevel;

enum PicAudioLogLevelValue {
  PICAUDIO_LOG_DEBUG = 0u,
  PICAUDIO_LOG_INFO = 1u,
  PICAUDIO_LOG_WARN = 2u,
  PICAUDIO_LOG_ERROR = 3u
};

/** @brief Status codes returned by codec read operations. */
typedef uint32_t PicAudioCodecReadStatus;

enum PicAudioCodecReadStatusValue {
  PICAUDIO_CODEC_OK = 0u,
  PICAUDIO_CODEC_EOF = 1u,
  PICAUDIO_CODEC_ERROR = 2u
};

/** @brief Opaque pointer to a plugin-owned instance. */
typedef void *PicAudioPluginHandle;

/** @brief Opaque pointer to a plugin-owned DSP processing instance. */
typedef void *PicAudioDspInstance;

/** @brief Opaque pointer to a plugin-owned codec stream instance. */
typedef void *PicAudioCodecStream;

/** @brief Callback executed on the host UI thread. */
typedef void (*PicAudioMainThreadCallback)(void *user_data);

/** @brief Key-value color token pair for dynamic theming. */
typedef struct PicAudioColorToken {
  const char *key;
  const char *hex_color;
} PicAudioColorToken;

/** @brief Action button descriptor displayed on a plugin's preferences card. */
typedef struct PicAudioCustomAction {
  uint32_t struct_size;
  const char *id;
  const char *label;
  const char *tooltip;
  const char *icon_name;
  uint8_t is_primary; /**< Non-zero for primary/highlighted styling. */
} PicAudioCustomAction;

/** @brief Plain C track metadata descriptor. All strings are UTF-8. */
typedef struct PicAudioTrackInfo {
  uint32_t struct_size;
  const char *id;
  const char *title;
  const char *artist;
  const char *album;
  const char *album_artist;
  const char *genre;
  const char *file_path;
  uint32_t year;
  uint32_t track_number;
  uint32_t disc_number;
  uint32_t sample_rate;
  uint32_t bitrate;
  uint32_t bit_depth;
  uint8_t channels;
  uint64_t duration_ms;
} PicAudioTrackInfo;

/** @brief Mutable metadata fields populated by metadata enrichers or codecs. */
typedef struct PicAudioMetadataOutput {
  uint32_t struct_size;
  char title[256];
  char artist[256];
  char album[256];
  char album_artist[256];
  char genre[128];
  char codec[64];
  uint32_t year;
  uint32_t track_number;
  uint32_t disc_number;
  uint32_t sample_rate;
  uint32_t bitrate;
  uint32_t bit_depth;
  uint8_t channels;
  uint64_t duration_ms;
} PicAudioMetadataOutput;

/** @brief Audio stream format descriptor returned by codec plugins. */
typedef struct PicAudioAudioFormat {
  uint32_t struct_size;
  uint32_t sample_rate;
  uint32_t channels;
  uint32_t bit_depth;
  uint32_t bitrate;
  uint64_t duration_ms;
  uint8_t seekable; /**< Non-zero if random seeking is supported. */
  char codec_name[64];
} PicAudioAudioFormat;

/** @brief Static plugin identification metadata embedded in descriptor. */
typedef struct PicAudioPluginInfo {
  uint32_t struct_size;
  const char *id;
  const char *name;
  const char *version;
  const char *author;
  const char *description;
  uint32_t api_version;
  PicAudioCapabilities capabilities;
} PicAudioPluginInfo;

/**
 * @brief Host services provided to each loaded plugin instance.
 *
 * All path, setting, logging, and theme override calls are automatically
 * scoped to the plugin instance receiving this table.
 */
typedef struct PicAudioHostApi {
  uint32_t struct_size;
  uint32_t api_version;
  const char *host_version;
  const char *platform_tag;
  void *host_context;

  /** @brief Emit a log line attributed to this plugin. Thread-safe. */
  void (*log)(void *host_context, PicAudioLogLevel level, const char *message);

  /** @brief Write UTF-8 path to this plugin's writable data directory. */
  size_t (*get_data_dir)(void *host_context, char *out_buf, size_t max_len);

  /** @brief Write UTF-8 path to this plugin's writable config directory. */
  size_t (*get_config_dir)(void *host_context, char *out_buf, size_t max_len);

  /** @brief Read a persisted string setting scoped to this plugin. */
  size_t (*get_setting)(void *host_context, const char *key, char *out_buf,
                        size_t max_len);

  /** @brief Persist a string setting scoped to this plugin. */
  int (*set_setting)(void *host_context, const char *key, const char *value);

  /** @brief Remove a persisted setting scoped to this plugin. */
  int (*remove_setting)(void *host_context, const char *key);

  /** @brief Schedule a callback to run asynchronously on the UI thread. */
  void (*invoke_on_main_thread)(void *host_context,
                                PicAudioMainThreadCallback cb, void *user_data);

  /** @brief Navigate the host main window to a workspace view index. */
  void (*navigate_to_view)(void *host_context, int view_mode);

  /** @brief Display a non-blocking toast notification ("info", "success",
   * "warning", "error"). */
  void (*show_toast)(void *host_context, const char *message,
                     const char *level);

  /** @brief Notify the host to re-query this plugin's UI actions/state. */
  void (*refresh_plugins_ui)(void *host_context);

  /** @brief Read an active theme token value (e.g. "accent", "background"). */
  size_t (*get_theme_token)(void *host_context, const char *token_key,
                            char *out_buf, size_t max_len);

  /** @brief Push dynamic theme color overrides (thread-safe). */
  void (*set_theme_overrides)(void *host_context,
                              const PicAudioColorToken *tokens, size_t count);

  /** @brief Clear all theme color overrides owned by this plugin. */
  void (*clear_theme_overrides)(void *host_context);

  /** @brief Query current playback state. */
  PicAudioPlaybackState (*get_playback_state)(void *host_context);

  /**
   * @brief Copy current track info into out_track, backing strings in str_buf.
   * @return Non-zero if a track is active, 0 otherwise.
   */
  int (*get_current_track)(void *host_context, PicAudioTrackInfo *out_track,
                           char *str_buf, size_t str_buf_len);

  /** @brief Query current track-relative playback position in ms. */
  uint64_t (*get_position_ms)(void *host_context);

  /** @brief Query current track duration in ms. */
  uint64_t (*get_duration_ms)(void *host_context);

  /** @brief Query normalized playback volume in [0.0, 1.0]. */
  float (*get_volume)(void *host_context);

  /** @brief Set normalized playback volume in [0.0, 1.0]. */
  void (*set_volume)(void *host_context, float volume);

  /** @brief Execute a playback transport command. */
  void (*control_playback)(void *host_context, PicAudioPlaybackCommand cmd,
                           uint64_t arg_ms);

  /* --- Added in API v2.1 (check struct_size before calling) --- */

  /** @brief Open an http/https URL in the user's default browser. */
  int (*open_url)(void *host_context, const char *url);

  /**
   * @brief Copy raw artwork bytes and MIME type for the active track.
   * If out_buf is NULL or max_len is 0, returns required byte count.
   */
  size_t (*get_track_artwork)(void *host_context, uint8_t *out_buf,
                            size_t max_len, char *out_mime,
                            size_t mime_max_len);

  /** @brief Return number of upcoming items in the playback queue. */
  size_t (*get_queue_count)(void *host_context);

  /**
   * @brief Copy metadata for upcoming queue item at index.
   * @return Non-zero if index is valid and out_track was populated.
   */
  int (*get_queue_item)(void *host_context, size_t index,
                        PicAudioTrackInfo *out_track, char *str_buf,
                        size_t str_buf_len);

  /** @brief Jump playback to upcoming queue item at index. */
  void (*play_queue_index)(void *host_context, size_t index);

  /** @brief Query repeat mode, shuffle mode, and mute state. */
  void (*get_playback_modes)(void *host_context, uint32_t *out_repeat_mode,
                             uint32_t *out_shuffle_mode, uint8_t *out_muted);

  /** @brief Set repeat mode (PicAudioRepeatModeValue). */
  void (*set_repeat_mode)(void *host_context, uint32_t mode);

  /** @brief Set shuffle mode (PicAudioShuffleModeValue). */
  void (*set_shuffle_mode)(void *host_context, uint32_t mode);

  /** @brief Set mute state (non-zero to mute). */
  void (*set_muted)(void *host_context, uint8_t muted);

  /* --- Added in API v2.2 (check struct_size before calling) --- */

  /**
   * @brief Notify the host that a dockable panel should be re-rendered.
   * Thread-safe; queued onto the UI thread. Pass NULL panel_id to refresh all.
   */
  void (*notify_panel_updated)(void *host_context, const char *panel_id);

  /**
   * @brief Open an existing local image or document file with the OS default
   * application (e.g. album scan image or PDF booklet).
   * @return Non-zero if the host accepted the request.
   */
  int (*open_local_path)(void *host_context, const char *utf8_path);
} PicAudioHostApi;

/* --- Capability Function-Pointer Vtables --- */

/** @brief Non-real-time playback and transport notifications. */
typedef struct PicAudioPlaybackEventsVtable {
  uint32_t struct_size;
  void (*on_track_started)(PicAudioPluginHandle plugin,
                           const PicAudioTrackInfo *track);
  void (*on_playback_state_changed)(PicAudioPluginHandle plugin,
                                    PicAudioPlaybackState state);
  void (*on_position_changed)(PicAudioPluginHandle plugin,
                              uint64_t position_ms, uint64_t duration_ms);
  void (*on_track_seeked)(PicAudioPluginHandle plugin, uint64_t position_ms);
} PicAudioPlaybackEventsVtable;

/** @brief Lyrics provider interface (invoked off the UI thread). */
typedef struct PicAudioLyricsVtable {
  uint32_t struct_size;
  /**
   * @brief Write plain or LRC-formatted UTF-8 lyrics into out_buffer.
   * @return Number of bytes written (excluding null terminator), or 0 if none.
   */
  size_t (*fetch_lyrics)(PicAudioPluginHandle plugin,
                         const PicAudioTrackInfo *track, char *out_buffer,
                         size_t max_len);
} PicAudioLyricsVtable;

/** @brief Scrobbler interface (now-playing & scrobble threshold events). */
typedef struct PicAudioScrobblerVtable {
  uint32_t struct_size;
  void (*on_now_playing)(PicAudioPluginHandle plugin,
                         const PicAudioTrackInfo *track);
  void (*on_track_scrobbled)(PicAudioPluginHandle plugin,
                             const PicAudioTrackInfo *track,
                             uint64_t timestamp_unix_sec);
} PicAudioScrobblerVtable;

/** @brief Metadata enricher interface invoked for tracks during enrichment. */
typedef struct PicAudioMetadataVtable {
  uint32_t struct_size;
  /** @return Non-zero if out_metadata contains updated fields. */
  int (*enrich_metadata)(PicAudioPluginHandle plugin,
                         const PicAudioTrackInfo *in_track,
                         PicAudioMetadataOutput *out_metadata);
} PicAudioMetadataVtable;

/** @brief Library scan and indexing notification hooks. */
typedef struct PicAudioLibraryEventsVtable {
  uint32_t struct_size;
  void (*on_track_indexed)(PicAudioPluginHandle plugin,
                           const PicAudioTrackInfo *track);
  void (*on_scan_completed)(PicAudioPluginHandle plugin, size_t total_tracks);
} PicAudioLibraryEventsVtable;

/**
 * @brief Real-time DSP effect processor registered into the engine DSP chain.
 *
 * process_f32 runs on the real-time audio thread and must avoid heap
 * allocations, blocking syscalls, and contended mutex locks.
 */
typedef struct PicAudioDspVtable {
  uint32_t struct_size;
  const char *dsp_id;
  const char *dsp_name;
  PicAudioDspInstance (*create_instance)(PicAudioPluginHandle plugin);
  void (*destroy_instance)(PicAudioPluginHandle plugin,
                           PicAudioDspInstance inst);
  void (*prepare)(PicAudioDspInstance inst, uint32_t sample_rate,
                  uint32_t channels);
  void (*reset)(PicAudioDspInstance inst);
  void (*process_f32)(PicAudioDspInstance inst, float *interleaved_samples,
                      size_t frames, uint32_t sample_rate, uint32_t channels);
  int32_t (*get_latency_frames)(PicAudioDspInstance inst);
} PicAudioDspVtable;

/** @brief Custom visualizer plugin interface (pull-based bands). */
typedef struct PicAudioVisualizerVtable {
  uint32_t struct_size;
  void (*process_audio_buffer)(PicAudioPluginHandle plugin,
                               const float *samples, size_t frames,
                               uint32_t sample_rate, uint8_t channels);
  size_t (*get_frequency_bands)(PicAudioPluginHandle plugin, float *out_bands,
                                size_t max_bands);
  int (*is_enabled)(PicAudioPluginHandle plugin);
  void (*set_enabled)(PicAudioPluginHandle plugin, int enabled);
} PicAudioVisualizerVtable;

/** @brief Dynamic theme override provider interface. */
typedef struct PicAudioThemeVtable {
  uint32_t struct_size;
  size_t (*get_theme_overrides)(PicAudioPluginHandle plugin,
                                PicAudioColorToken *out_tokens,
                                size_t max_tokens);
  void (*on_base_theme_changed)(PicAudioPluginHandle plugin,
                                const char *theme_id);
} PicAudioThemeVtable;

/** @brief Popup window and custom card action interface for UI plugins. */
typedef struct PicAudioUiVtable {
  uint32_t struct_size;
  /**
   * @brief Query custom actions for the plugin card.
   * If out_actions is NULL or max_actions is 0, return total action count.
   */
  size_t (*get_custom_actions)(PicAudioPluginHandle plugin,
                               PicAudioCustomAction *out_actions,
                               size_t max_actions);
  int (*trigger_action)(PicAudioPluginHandle plugin, const char *action_id);
  int (*has_window)(PicAudioPluginHandle plugin);
  int (*show_window)(PicAudioPluginHandle plugin);
  int (*hide_window)(PicAudioPluginHandle plugin);
  int (*is_window_visible)(PicAudioPluginHandle plugin);
} PicAudioUiVtable;

/**
 * @brief Audio codec decoder and metadata probe interface.
 *
 * Extensions must be comma-separated lowercase strings without leading dots
 * (e.g. "custom,rawpcm"). Registered into PicAudio's AudioLoader.
 */
typedef struct PicAudioCodecVtable {
  uint32_t struct_size;
  const char *codec_name;
  const char *(*get_extensions)(PicAudioPluginHandle plugin);
  /** @return Non-zero if metadata was populated from file_path. */
  int (*probe_metadata)(PicAudioPluginHandle plugin, const char *file_path,
                        PicAudioMetadataOutput *out_metadata);
  PicAudioCodecStream (*open)(PicAudioPluginHandle plugin,
                              const char *file_path,
                              PicAudioAudioFormat *out_format);
  void (*close)(PicAudioPluginHandle plugin, PicAudioCodecStream stream);
  PicAudioCodecReadStatus (*read_pcm_f32)(PicAudioPluginHandle plugin,
                                          PicAudioCodecStream stream,
                                          float *out_interleaved,
                                          size_t max_frames,
                                          size_t *out_frames_read);
  int (*seek)(PicAudioPluginHandle plugin, PicAudioCodecStream stream,
              uint64_t position_ms);
} PicAudioCodecVtable;

/** @brief Declarative configuration field rendered by the host UI. */
typedef struct PicAudioSettingField {
  uint32_t struct_size;
  const char *key;
  const char *label;
  const char *description;
  const char *default_value;
  const char *options_csv; /**< Comma-separated choices for ENUM fields. */
  int32_t min_val;         /**< Minimum value for INT fields. */
  int32_t max_val;         /**< Maximum value for INT fields. */
  PicAudioSettingType type;
} PicAudioSettingField;

/**
 * @brief Declarative settings schema interface for headless or UI plugins.
 *
 * Host persists values under the plugin's setting namespace (readable via
 * host->get_setting) and calls on_setting_changed immediately on update.
 */
typedef struct PicAudioSettingsVtable {
  uint32_t struct_size;
  /**
   * @brief Populate setting field descriptors.
   * If out_fields is NULL or max_fields is 0, return total field count.
   */
  size_t (*get_fields)(PicAudioPluginHandle plugin,
                       PicAudioSettingField *out_fields, size_t max_fields);
  /** @brief Invoked after host persists an updated setting value. */
  void (*on_setting_changed)(PicAudioPluginHandle plugin, const char *key,
                             const char *value);
} PicAudioSettingsVtable;

/* --- Declarative Dockable Panels (API v2.2, PICAUDIO_CAP_PANEL) --- */

/** @brief Node types supported by host-rendered dockable plugin panels. */
typedef uint32_t PicAudioPanelNodeType;

enum PicAudioPanelNodeTypeValue {
  PICAUDIO_PANEL_NODE_TEXT = 0u,      /**< Plain, bold, or muted text label. */
  PICAUDIO_PANEL_NODE_IMAGE = 1u,     /**< Local path or picaudio://current_artwork. */
  PICAUDIO_PANEL_NODE_BUTTON = 2u,    /**< Clickable themed button. */
  PICAUDIO_PANEL_NODE_TABS = 3u,      /**< Comma-separated tab bar in label. */
  PICAUDIO_PANEL_NODE_PROGRESS = 4u,  /**< Horizontal bar for float_value [0..1]. */
  PICAUDIO_PANEL_NODE_SEPARATOR = 5u, /**< Thin themed divider line. */
  PICAUDIO_PANEL_NODE_SPACER = 6u,    /**< Flexible layout spacer. */
  PICAUDIO_PANEL_NODE_ROW = 7u,       /**< Horizontal child container. */
  PICAUDIO_PANEL_NODE_COLUMN = 8u,    /**< Vertical child container. */
  PICAUDIO_PANEL_NODE_LIST_ITEM = 9u, /**< Clickable row with label and value. */
  PICAUDIO_PANEL_NODE_CANVAS = 10u    /**< CPU-rendered RGBA8888 frame surface. */
};

/** @brief Style and behavior flags for PicAudioPanelNode. */
typedef uint32_t PicAudioPanelNodeFlags;

enum PicAudioPanelNodeFlagValue {
  PICAUDIO_PANEL_FLAG_NONE = 0u,
  PICAUDIO_PANEL_FLAG_FILL = 1u << 0,      /**< Expand to fill available space. */
  PICAUDIO_PANEL_FLAG_WRAP = 1u << 1,      /**< Word-wrap text content. */
  PICAUDIO_PANEL_FLAG_CENTER = 1u << 2,    /**< Center-align text. */
  PICAUDIO_PANEL_FLAG_MUTED = 1u << 3,     /**< Use secondary/muted text color. */
  PICAUDIO_PANEL_FLAG_BOLD = 1u << 4,      /**< Render text bold. */
  PICAUDIO_PANEL_FLAG_PRIMARY = 1u << 5,   /**< Accent styling for buttons. */
  PICAUDIO_PANEL_FLAG_DISABLED = 1u << 6,  /**< Non-interactive disabled state. */
  PICAUDIO_PANEL_FLAG_ACTIVE = 1u << 7,    /**< Selected/highlighted state. */
  PICAUDIO_PANEL_FLAG_CLICKABLE = 1u << 8  /**< Emit CLICK event when tapped. */
};

/** @brief Event types dispatched from the host to a plugin panel. */
typedef uint32_t PicAudioPanelEventType;

enum PicAudioPanelEventTypeValue {
  PICAUDIO_PANEL_EVENT_CLICK = 0u,
  PICAUDIO_PANEL_EVENT_TAB_CHANGED = 1u, /**< int_value holds active tab index. */
  PICAUDIO_PANEL_EVENT_TIMER = 2u,       /**< Periodic tick while panel is visible. */
  PICAUDIO_PANEL_EVENT_SHOWN = 3u,       /**< Panel became visible. */
  PICAUDIO_PANEL_EVENT_HIDDEN = 4u       /**< Panel hidden or unloaded. */
};

/** @brief Metadata describing a dockable panel exported by a plugin. */
typedef struct PicAudioPanelDescriptor {
  uint32_t struct_size;
  const char *id;              /**< Unique panel id within the plugin. */
  const char *title;           /**< Display title in Workspace Layout & tabs. */
  const char *description;     /**< Short description in widget catalog. */
  const char *default_zone_id; /**< Suggested zone id (e.g. "rightSidebar"). */
  uint32_t preferred_refresh_ms; /**< 0 for event-driven; clamped >= 250ms. */
} PicAudioPanelDescriptor;

/**
 * @brief Flat POD UI node returned by render_panel().
 *
 * Hierarchy is expressed with parent_index (-1 for top-level, otherwise the
 * index of a preceding ROW or COLUMN node). All string pointers must remain
 * valid until render_panel() returns; the host copies them immediately.
 */
typedef struct PicAudioPanelNode {
  uint32_t struct_size;
  PicAudioPanelNodeType type;
  int32_t parent_index;
  uint32_t flags;
  const char *id;
  const char *label;
  const char *value;
  const char *tooltip;
  int32_t int_value;
  float float_value;
} PicAudioPanelNode;

/** @brief User interaction, visibility, or timer event for a dockable panel. */
typedef struct PicAudioPanelEvent {
  uint32_t struct_size;
  PicAudioPanelEventType type;
  const char *panel_id;
  const char *control_id;
  int32_t int_value;
  const char *str_value;
} PicAudioPanelEvent;

/** @brief Host-rendered dockable panel interface (PICAUDIO_CAP_PANEL). */
typedef struct PicAudioPanelVtable {
  uint32_t struct_size;
  /**
   * @brief Query dockable panels exported by this plugin.
   * If out_panels is NULL or max_panels is 0, return total panel count.
   */
  size_t (*get_panels)(PicAudioPluginHandle plugin,
                       PicAudioPanelDescriptor *out_panels, size_t max_panels);
  /**
   * @brief Populate flat UI nodes for panel_id.
   * If out_nodes is NULL or max_nodes is 0, return required node count.
   */
  size_t (*render_panel)(PicAudioPluginHandle plugin, const char *panel_id,
                         PicAudioPanelNode *out_nodes, size_t max_nodes);
  /** @brief Handle click, tab switch, visibility, or timer events. */
  void (*on_panel_event)(PicAudioPluginHandle plugin,
                         const PicAudioPanelEvent *event);
  /**
   * @brief Optional CPU-rendered RGBA8888 frame callback for CANVAS nodes.
   *
   * Drawn into a host-owned buffer of height * stride_bytes (4 bytes/pixel).
   * Host checks struct_size before calling, so plugins omitting this field
   * remain compatible. No GPU/shader context is provided at this stage.
   *
   * @return Non-zero if frame pixels were written.
   */
  int (*render_panel_frame)(PicAudioPluginHandle plugin, const char *panel_id,
                            const char *control_id, uint8_t *out_rgba,
                            uint32_t width, uint32_t height,
                            uint32_t stride_bytes);
} PicAudioPanelVtable;

/** @brief Root descriptor returned by picaudio_plugin_entry(). */
typedef struct PicAudioPluginDescriptor {
  uint32_t struct_size;
  uint32_t api_version;
  PicAudioPluginInfo info;

  /** @brief Allocate and initialize plugin state using host API services. */
  PicAudioPluginHandle (*create)(const PicAudioHostApi *host);

  /** @brief Tear down and free plugin state. */
  void (*destroy)(PicAudioPluginHandle plugin);

  /** @brief Optional hook invoked after create() and capability registration. */
  void (*start)(PicAudioPluginHandle plugin);

  /** @brief Optional hook invoked before destroy(). */
  void (*stop)(PicAudioPluginHandle plugin);

  /**
   * @brief Return a pointer to the capability vtable for a single flag,
   * or NULL if not implemented.
   */
  const void *(*get_interface)(PicAudioPluginHandle plugin,
                               uint32_t capability);
} PicAudioPluginDescriptor;

/** @brief Signature of the exported plugin entry-point function. */
typedef const PicAudioPluginDescriptor *(*PicAudioPluginEntryFunc)(void);

#ifdef __cplusplus
}
#endif

#endif /* PICAUDIO_PLUGIN_H */
