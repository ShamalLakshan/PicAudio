# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.1.0-beta.2] - 2026-11-30

### Fixed
- **Windows Build & Packaging**: Resolved MSVC compilation and linking issues in `WasapiAudioSink` (`NOMINMAX`, `KSAUDIO_SPEAKER_*` channel masks, UTF-16 to UTF-8 conversion), missing `<array>`/`<optional>` headers, `PkgConfig` imported targets for FFmpeg/ICU/SQLite/TagLib, and multi-config plugin output directories. Fixed PowerShell staging for built-in plugins (`spectrum_visualizer`, `lyrics_scrobbler`) and `.sha256` checksums, excluded `portable.dat`/`data` from the NSIS installer, and added `qt.conf` for self-contained Qt plugin/QML resolution.
- **Linux AppImage & QML Compatibility**: Fixed Qt 6.4/6.6 QML directory imports (`VectorIcon` in `AlbumAndTracksView` and `AlbumCoversGridView`), removed undefined `Theme.fontSizeMedium` references, added null guards in `ResizeGrip` and `Main`, updated `AppMenuBar` delegates, and fixed AppImage `.DirIcon` (PNG) and `.zsync` output directory placement.
- **Plugin Discovery**: Added `../lib/picaudio/plugins` and `../lib64/picaudio/plugins` to bundled plugin search paths for AppImage/installed layouts.

### Changed
- **Release & CI Pipelines**: Added `vcpkg` binary archive caching, bounded Linux CMake `--parallel` builds to `nproc`, added standalone Windows and Xvfb Linux AppImage `--check-qml` smoke tests, guarded `Publish Release` to skip branch dry-runs without a `release_tag`, and removed duplicate versionless release files.
- **QML Test Coverage**: Expanded `QmlComponentValidationTest` in `tests/test_qml_components.cpp` to validate all 54 application QML files.

## [0.1.0-beta.1] - 2026-11-19

### Added
- Native bit-perfect audio engine replacing GStreamer pipeline with in-process FFmpeg decoders and TagLib readers.
- Real-time parametric equalizer with ISO 10/15/31 band modes and AutoEq headphone profile database.
- Multi-channel matrix processor (stereo, 5.1 surround, 7.1 cinema upmix/downmix) with live RMS VU meters.
- Extensible C ABI plugin system supporting runtime plugin installation via drag-and-drop and single-file `.paplugin` bundles.
- Real-time audio visualizers (fluid waveform and multi-band FFT/VU spectrum bars) with dedicated floating visualizer window.
- Custom theme engine with dynamic hot-reloading and comfortable display density presets.
- CUE sheet parsing and multi-track album splitting for single-file FLAC/WAV/APE/MP3 album images.
- Cross-platform packaging pipeline: Linux AppImage with `.zsync` delta updates, Windows portable ZIP, NSIS setup installer, and developer Plugin SDK.
