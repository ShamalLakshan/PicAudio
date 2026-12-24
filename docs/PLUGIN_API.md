# PicAudio Plugin SDK (C ABI v2.1)

PicAudio exposes a pure C ABI (`sdk/include/picaudio/plugin/picaudio_plugin.h`) so third-party developers can build dynamic plugins (`.so`, `.dll`, `.dylib`) in C, C++, Rust, Zig, or any language capable of exporting a C symbol. No C++ vtables, STL containers, or exceptions cross the plugin boundary.

## Entry Point

Every plugin must export a single C symbol:

```c
PICAUDIO_PLUGIN_EXPORT const PicAudioPluginDescriptor *picaudio_plugin_entry(void);
```

The returned `PicAudioPluginDescriptor` must set `struct_size = sizeof(PicAudioPluginDescriptor)` and `api_version = PICAUDIO_PLUGIN_API_VERSION` (`2.1.0`). Every struct in the ABI starts with `uint32_t struct_size` for forward/backward compatibility.

## Capabilities

Plugins declare any bitmask combination of `PicAudioCapabilityFlag` and return the matching C function-pointer vtable from `descriptor->get_interface(handle, capability)`:

| Flag | Manifest Name | Vtable Struct | Purpose |
| --- | --- | --- | --- |
| `PICAUDIO_CAP_PLAYBACK_EVENTS` | `playback_events` | `PicAudioPlaybackEventsVtable` | Non-RT track started, state change, position, and seek events (Discord RPC, reporters). |
| `PICAUDIO_CAP_SCROBBLER` | `scrobbler` | `PicAudioScrobblerVtable` | Now-playing and scrobble threshold notifications. |
| `PICAUDIO_CAP_LYRICS` | `lyrics` | `PicAudioLyricsVtable` | Async off-UI-thread lyrics provider receiving full `PicAudioTrackInfo`. |
| `PICAUDIO_CAP_METADATA_ENRICHER` | `metadata_enricher` | `PicAudioMetadataVtable` | Metadata tag enrichment hook. |
| `PICAUDIO_CAP_LIBRARY_EVENTS` | `library_events` | `PicAudioLibraryEventsVtable` | Track indexed and library scan completion events. |
| `PICAUDIO_CAP_DSP` | `dsp` | `PicAudioDspVtable` | Real-time PCM DSP node registered into PicAudio's `DspRegistry`. |
| `PICAUDIO_CAP_VISUALIZER` | `visualizer` | `PicAudioVisualizerVtable` | Optional custom spectrum visualizer selectable alongside the built-in FFT spectrum. |
| `PICAUDIO_CAP_THEME` | `theme` | `PicAudioThemeVtable` | Dynamic theme color token overrides (automatically restored on unload). |
| `PICAUDIO_CAP_UI` | `ui` | `PicAudioUiVtable` | Popup window controls (`has_window`, `show_window`, `hide_window`, `is_window_visible`) and dynamic custom actions. |
| `PICAUDIO_CAP_CODEC` | `codec` | `PicAudioCodecVtable` | Audio decoder and metadata probe registered into `AudioLoader`. |
| `PICAUDIO_CAP_SETTINGS` | `settings` | `PicAudioSettingsVtable` | Declarative settings schema (`STRING`, `SECRET`, `BOOL`, `INT`, `ENUM`, `READONLY`) rendered in the host's Configure dialog. |

Headless plugins (scrobblers, reporters, codecs, DSPs, metadata enrichers) do not need to implement `PICAUDIO_CAP_UI` or provide a popup window to expose settings.

## Host API (`PicAudioHostApi`)

When PicAudio calls `descriptor->create(const PicAudioHostApi *host)`, each plugin receives its own plugin-scoped host table providing:

- `log(ctx, level, message)` — thread-safe logging attributed to the plugin ID.
- `get_data_dir` / `get_config_dir` — writable plugin-isolated folders (respects portable mode).
- `get_setting` / `set_setting` / `remove_setting` — persistent per-plugin key-value storage.
- `invoke_on_main_thread(ctx, cb, user_data)` — queued dispatch onto the UI thread.
- `navigate_to_view`, `show_toast`, `refresh_plugins_ui`.
- `get_theme_token`, `set_theme_overrides`, `clear_theme_overrides` — thread-safe dynamic theming.
- `get_playback_state`, `get_current_track`, `get_position_ms`, `get_duration_ms`, `get_volume`, `set_volume`, `control_playback`.
- *(v2.1, check `struct_size` before calling)*:
  - `open_url(ctx, url)` — opens `http://` or `https://` URLs in the default browser.
  - `get_track_artwork(ctx, out_buf, max_len, out_mime, mime_max_len)` — raw cover art bytes and magic-byte-verified MIME type.
  - `get_queue_count(ctx)`, `get_queue_item(ctx, index, out_track, str_buf, str_buf_len)`, `play_queue_index(ctx, index)`.
  - `get_playback_modes(ctx, out_repeat, out_shuffle, out_muted)`, `set_repeat_mode`, `set_shuffle_mode`, `set_muted`.

## Manifest (`plugin.json`)

See [`docs/plugin-schema.json`](plugin-schema.json). Required fields are `id`, `name`, `version`, `author`, `description`, `targetApiVersion` (`"2.1.0"` or `"2.0.0"`), and `capabilities`. Optional `entryPoint` must be a safe relative path inside the plugin directory.

## Packaging (`.paplugin`)

A `.paplugin` archive is a ZIP file containing `plugin.json` at the root (or one folder deep) plus platform folders (`linux-x64/`, `windows-x64/`, `macos-arm64/`, etc.) holding the compiled shared library. PicAudio validates path traversal safety, API major version, and matching platform binary before performing an atomic backup/replace install.

See `sdk/templates/sample_plugin.c` for a minimal standalone pure-C plugin template.
