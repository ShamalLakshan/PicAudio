#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace adapters {

/**
 * @brief Stream properties and container metadata probed via FFmpeg.
 */
struct ProbedAudioInfo {
  bool valid{false};
  uint32_t sampleRate{0};
  uint8_t bitDepth{16};
  uint8_t channels{0};
  uint32_t bitrate{0};
  uint64_t durationMs{0};
  std::string codec;
  bool isLossless{false};
  bool isDsd{false};

  std::string title;
  std::string artist;
  std::string album;
  std::string albumArtist;
  std::string genre;
  std::string comment;
  std::string lyrics;
  uint32_t year{0};
  uint32_t trackNumber{0};
  uint32_t discNumber{1};

  float replayGainTrackGain{0.0f};
  float replayGainTrackPeak{1.0f};
  float replayGainAlbumGain{0.0f};
  float replayGainAlbumPeak{1.0f};
  bool hasReplayGain{false};

  std::vector<uint8_t> coverArtData;
};

/**
 * @brief Registry and runtime FFmpeg verifier for supported audio formats.
 */
class SupportedAudioFormats {
public:
  /**
   * @brief Normalizes an extension to lowercase with a leading dot.
   * @param extension Extension with or without leading dot.
   * @return Normalized extension (e.g. ".flac"), or empty string if input is empty.
   */
  static std::string normalizeExtension(std::string extension);

  /**
   * @brief Checks whether the extension belongs to the known audio format table.
   * @param extension Extension with or without leading dot.
   * @return True if present in the format table.
   */
  static bool isKnownAudioExtension(const std::string &extension);

  /**
   * @brief Checks whether the extension is supported by both the format table
   * and the active FFmpeg demuxer/decoder runtime.
   * @param extension Extension with or without leading dot.
   * @return True if files of this format can be scanned and decoded.
   */
  static bool isExtensionSupported(const std::string &extension);

  /**
   * @brief Returns all extensions currently supported by the runtime.
   * @param withDot If true, prefixes each extension with '.'.
   * @return Ordered list of supported extensions.
   */
  static std::vector<std::string> allSupportedExtensions(bool withDot = true);

  /**
   * @brief Returns the user-facing format filter group labels for Preferences.
   */
  static std::vector<std::string> allFormatFilterGroups();

  /**
   * @brief Returns the Preferences format filter group label for an extension.
   * @param extension Extension with or without leading dot.
   * @return Filter group name, or empty string if unknown.
   */
  static std::string filterGroupForExtension(const std::string &extension);

  /**
   * @brief Returns a fallback codec label for an extension.
   * @param extension Extension with or without leading dot.
   * @return Codec display string (e.g. "FLAC", "OPUS", "DSD").
   */
  static std::string defaultCodecForExtension(const std::string &extension);

  /**
   * @brief Converts an FFmpeg AVCodecID to a normalized codec label.
   * @param codecId FFmpeg AVCodecID integer value.
   * @param extension Optional file extension for container-specific PCM naming.
   * @return Normalized codec label (e.g. "FLAC", "AAC", "ALAC", "PCM").
   */
  static std::string codecNameFromAvCodecId(int codecId,
                                            const std::string &extension = "");

  /**
   * @brief Probes an audio file with FFmpeg to verify decode capability and
   * extract stream properties, tags, and attached cover art.
   * @param filePath UTF-8 local file path.
   * @param outInfo Populated stream info when probe succeeds.
   * @return True if the file contains a valid, decodable audio stream.
   */
  static bool probePlayableAudio(const std::string &filePath,
                                 ProbedAudioInfo &outInfo);

  /**
   * @brief Extracts attached picture bytes from container streams via FFmpeg.
   * @param filePath UTF-8 local file path.
   * @param outData Populated image bytes if present.
   * @return True if non-empty cover art was extracted.
   */
  static bool extractAttachedPicture(const std::string &filePath,
                                     std::vector<uint8_t> &outData);
};

} // namespace adapters
