#pragma once

#include "core/entities/Track.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace adapters {

/**
 * @brief CUE sheet parser and updater supporting TRACK, INDEX 00/01, TITLE,
 * PERFORMER, SONGWRITER, embedded CUE sheets, and frame-to-millisecond
 * conversion.
 */
class CueSheetParser {
public:
  /**
   * @brief Parses an external .cue file into discrete virtual tracks.
   * @param cueFilePath Absolute path to the .cue sheet file.
   * @param audioFileDurationMs Optional known duration of the underlying audio
   * file.
   * @return Vector of parsed virtual tracks.
   */
  static std::vector<core::Track> parseFile(const std::string &cueFilePath,
                                            uint64_t audioFileDurationMs = 0);

  /**
   * @brief Parses CUE sheet textual content (e.g. from embedded tags) into
   * virtual tracks.
   * @param cueContent Raw CUE sheet text content.
   * @param baseAudioPath Path to the companion or container audio file.
   * @param audioFileDurationMs Known duration of the companion audio file.
   * @return Vector of parsed virtual tracks.
   */
  static std::vector<core::Track> parseString(const std::string &cueContent,
                                              const std::string &baseAudioPath,
                                              uint64_t audioFileDurationMs = 0);

  /**
   * @brief Converts a CUE MM:SS:FF timestamp string into milliseconds.
   * @param timestamp String in "MM:SS:FF" format (FF = 75 frames per second).
   * @return Milliseconds timestamp.
   */
  static uint64_t parseIndexTimestampMs(const std::string &timestamp);

  /**
   * @brief Resolves companion audio file from a CUE sheet path and referenced
   * filename.
   * @param cueFilePath Absolute path to the .cue sheet file.
   * @param referencedFilename Filename specified in the CUE sheet's FILE
   * command (if any).
   * @return Absolute path to the companion audio file, or empty string if not
   * found.
   */
  static std::string
  resolveAudioFile(const std::string &cueFilePath,
                   const std::string &referencedFilename = "");

  /**
   * @brief Finds an external .cue sheet in the same directory that references
   * the given audio file.
   */
  static std::string findCompanionCueFile(const std::string &audioFilePath);

  /**
   * @brief Updates album-level and/or per-track metadata in an external .cue
   * file atomically, preserving FILE, INDEX, and unrelated REM lines.
   * @param cueFilePath Path to the .cue sheet file.
   * @param trackNumber 1-based track number to edit (0 edits album-level only).
   * @param tags Map supporting title, artist, album, albumArtist, genre, year,
   * discNumber.
   * @param backupDir Optional directory where an unmodified original copy is
   * saved once before first edit.
   * @param outError Optional error message on failure.
   * @return True on success.
   */
  static bool
  updateCueTrackTags(const std::string &cueFilePath, uint32_t trackNumber,
                     const std::unordered_map<std::string, std::string> &tags,
                     const std::string &backupDir = "",
                     std::string *outError = nullptr);
};

} // namespace adapters
