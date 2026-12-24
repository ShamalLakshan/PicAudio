#include "SupportedAudioFormats.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string_view>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/mathematics.h>
#include <libavutil/samplefmt.h>
}

namespace fs = std::filesystem;

namespace adapters {

namespace {

struct FormatSpec {
  const char *ext;
  const char *filterGroup;
  const char *defaultCodec;
  std::array<const char *, 2> demuxers;
  std::array<AVCodecID, 4> requiredCodecs;
};

constexpr std::array<FormatSpec, 52> kFormatSpecs{{
    // Lossless & Hi-Res PCM / Containers
    {".flac", "FLAC", "FLAC", {"flac", "ogg"}, {AV_CODEC_ID_FLAC, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".wav", "WAV", "WAV", {"wav", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".w64", "CAF / AU / W64", "WAV", {"w64", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".aiff", "AIFF", "AIFF", {"aiff", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".aif", "AIFF", "AIFF", {"aiff", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".aifc", "AIFF", "AIFF", {"aiff", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".caf", "CAF / AU / W64", "CAF", {"caf", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".au", "CAF / AU / W64", "AU", {"au", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".snd", "CAF / AU / W64", "AU", {"au", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".alac", "ALAC", "ALAC", {"mov", "caf"}, {AV_CODEC_ID_ALAC, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".ape", "APE", "APE", {"ape", nullptr}, {AV_CODEC_ID_APE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".wv", "WavPack", "WAVPACK", {"wv", nullptr}, {AV_CODEC_ID_WAVPACK, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".tak", "TAK / TTA", "TAK", {"tak", nullptr}, {AV_CODEC_ID_TAK, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".tta", "TAK / TTA", "TTA", {"tta", nullptr}, {AV_CODEC_ID_TTA, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".shn", "TAK / TTA", "SHN", {"shn", nullptr}, {AV_CODEC_ID_SHORTEN, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".mlp", "AC3 / DTS", "MLP", {"mlp", nullptr}, {AV_CODEC_ID_MLP, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".thd", "AC3 / DTS", "TRUEHD", {"truehd", nullptr}, {AV_CODEC_ID_TRUEHD, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},

    // DSD / 1-bit Formats
    {".dsf", "DSD (DSF/DFF)", "DSD", {"dsf", nullptr}, {AV_CODEC_ID_DSD_LSBF_PLANAR, AV_CODEC_ID_DSD_MSBF_PLANAR, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".dff", "DSD (DSF/DFF)", "DSD", {"iff", nullptr}, {AV_CODEC_ID_DSD_MSBF, AV_CODEC_ID_DSD_LSBF, AV_CODEC_ID_DST, AV_CODEC_ID_NONE}},
    {".wsd", "DSD (DSF/DFF)", "DSD", {"wsd", nullptr}, {AV_CODEC_ID_DSD_MSBF, AV_CODEC_ID_DSD_LSBF, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},

    // MPEG / MP4 / AAC
    {".mp3", "MP3", "MP3", {"mp3", nullptr}, {AV_CODEC_ID_MP3, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".mp2", "MP3", "MP2", {"mp3", nullptr}, {AV_CODEC_ID_MP2, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".mp1", "MP3", "MP1", {"mp3", nullptr}, {AV_CODEC_ID_MP1, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".mpa", "MP3", "MP2", {"mp3", nullptr}, {AV_CODEC_ID_MP2, AV_CODEC_ID_MP3, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".aac", "AAC", "AAC", {"aac", nullptr}, {AV_CODEC_ID_AAC, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".adts", "AAC", "AAC", {"aac", nullptr}, {AV_CODEC_ID_AAC, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".m4a", "M4A", "AAC", {"mov", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".m4b", "M4A", "AAC", {"mov", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".m4r", "M4A", "AAC", {"mov", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".mp4", "M4A", "AAC", {"mov", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},

    // Ogg / Xiph
    {".ogg", "OGG", "VORBIS", {"ogg", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".oga", "OGG", "VORBIS", {"ogg", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".opus", "OPUS", "OPUS", {"ogg", nullptr}, {AV_CODEC_ID_OPUS, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".spx", "Minor / Other", "SPEEX", {"ogg", nullptr}, {AV_CODEC_ID_SPEEX, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},

    // WMA / Musepack / Matroska
    {".wma", "WMA", "WMA", {"asf", nullptr}, {AV_CODEC_ID_WMAV1, AV_CODEC_ID_WMAV2, AV_CODEC_ID_WMAPRO, AV_CODEC_ID_WMALOSSLESS}},
    {".asf", "WMA", "WMA", {"asf", nullptr}, {AV_CODEC_ID_WMAV1, AV_CODEC_ID_WMAV2, AV_CODEC_ID_WMAPRO, AV_CODEC_ID_WMALOSSLESS}},
    {".mpc", "MPC", "MPC", {"mpc", "mpc8"}, {AV_CODEC_ID_MUSEPACK7, AV_CODEC_ID_MUSEPACK8, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".mp+", "MPC", "MPC", {"mpc", "mpc8"}, {AV_CODEC_ID_MUSEPACK7, AV_CODEC_ID_MUSEPACK8, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".mpp", "MPC", "MPC", {"mpc", "mpc8"}, {AV_CODEC_ID_MUSEPACK7, AV_CODEC_ID_MUSEPACK8, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".mka", "MKA / WebM", "MKA", {"matroska", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".weba", "MKA / WebM", "OPUS", {"matroska", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".webm", "MKA / WebM", "OPUS", {"matroska", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},

    // Surround / Broadcast
    {".ac3", "AC3 / DTS", "AC3", {"ac3", nullptr}, {AV_CODEC_ID_AC3, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".eac3", "AC3 / DTS", "E-AC3", {"eac3", nullptr}, {AV_CODEC_ID_EAC3, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".ec3", "AC3 / DTS", "E-AC3", {"eac3", nullptr}, {AV_CODEC_ID_EAC3, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".dts", "AC3 / DTS", "DTS", {"dts", nullptr}, {AV_CODEC_ID_DTS, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".dtshd", "AC3 / DTS", "DTS", {"dtshd", "dts"}, {AV_CODEC_ID_DTS, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},

    // Minor / Legacy Formats
    {".amr", "Minor / Other", "AMR", {"amr", nullptr}, {AV_CODEC_ID_AMR_NB, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".awb", "Minor / Other", "AMR", {"amr", nullptr}, {AV_CODEC_ID_AMR_WB, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".oma", "Minor / Other", "ATRAC", {"oma", nullptr}, {AV_CODEC_ID_ATRAC3, AV_CODEC_ID_ATRAC3P, AV_CODEC_ID_ATRAC3AL, AV_CODEC_ID_ATRAC3PAL}},
    {".vqf", "Minor / Other", "VQF", {"vqf", nullptr}, {AV_CODEC_ID_TWINVQ, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
    {".voc", "Minor / Other", "PCM", {"voc", nullptr}, {AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE, AV_CODEC_ID_NONE}},
}};

struct FormatContextGuard {
  AVFormatContext *ctx{nullptr};
  ~FormatContextGuard() {
    if (ctx) {
      avformat_close_input(&ctx);
    }
  }
};

struct CodecContextGuard {
  AVCodecContext *ctx{nullptr};
  ~CodecContextGuard() {
    if (ctx) {
      avcodec_free_context(&ctx);
    }
  }
};

fs::path pathFromUtf8(const std::string &utf8) {
#if defined(_WIN32)
  return fs::path(std::u8string_view(
      reinterpret_cast<const char8_t *>(utf8.data()), utf8.size()));
#else
  return fs::path(utf8);
#endif
}

std::string toLowerAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string toUpperAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return s;
}

std::string trimAscii(const std::string &str) {
  const auto start = str.find_first_not_of(" \t\r\n");
  if (start == std::string::npos) {
    return {};
  }
  const auto end = str.find_last_not_of(" \t\r\n");
  return str.substr(start, end - start + 1);
}

const FormatSpec *findFormatSpec(const std::string &normalizedExt) {
  for (const auto &spec : kFormatSpecs) {
    if (normalizedExt == spec.ext) {
      return &spec;
    }
  }
  return nullptr;
}

bool isRuntimeAvailableForSpec(const FormatSpec &spec) {
  bool hasDemuxer = false;
  for (const char *name : spec.demuxers) {
    if (name && av_find_input_format(name) != nullptr) {
      hasDemuxer = true;
      break;
    }
  }
  if (!hasDemuxer) {
    return false;
  }

  bool requiresSpecificCodec = false;
  for (AVCodecID codecId : spec.requiredCodecs) {
    if (codecId != AV_CODEC_ID_NONE) {
      requiresSpecificCodec = true;
      if (avcodec_find_decoder(codecId) != nullptr) {
        return true;
      }
    }
  }
  return !requiresSpecificCodec;
}

bool isEngineSampleFormatSupported(AVSampleFormat fmt) {
  switch (fmt) {
  case AV_SAMPLE_FMT_U8:
  case AV_SAMPLE_FMT_U8P:
  case AV_SAMPLE_FMT_S16:
  case AV_SAMPLE_FMT_S16P:
  case AV_SAMPLE_FMT_S32:
  case AV_SAMPLE_FMT_S32P:
  case AV_SAMPLE_FMT_FLT:
  case AV_SAMPLE_FMT_FLTP:
  case AV_SAMPLE_FMT_DBL:
  case AV_SAMPLE_FMT_DBLP:
    return true;
  default:
    return false;
  }
}

bool isDsdCodecId(AVCodecID id) {
  switch (id) {
  case AV_CODEC_ID_DSD_LSBF:
  case AV_CODEC_ID_DSD_MSBF:
  case AV_CODEC_ID_DSD_LSBF_PLANAR:
  case AV_CODEC_ID_DSD_MSBF_PLANAR:
  case AV_CODEC_ID_DST:
    return true;
  default:
    return false;
  }
}

bool isPcmCodecId(AVCodecID id) {
  const char *name = avcodec_get_name(id);
  return name && std::strncmp(name, "pcm_", 4) == 0;
}

bool isLosslessCodecId(AVCodecID id) {
  switch (id) {
  case AV_CODEC_ID_ALAC:
  case AV_CODEC_ID_WAVPACK:
  case AV_CODEC_ID_FLAC:
  case AV_CODEC_ID_TAK:
  case AV_CODEC_ID_TTA:
  case AV_CODEC_ID_APE:
  case AV_CODEC_ID_SHORTEN:
  case AV_CODEC_ID_WMALOSSLESS:
  case AV_CODEC_ID_MLP:
  case AV_CODEC_ID_TRUEHD:
  case AV_CODEC_ID_ATRAC3AL:
  case AV_CODEC_ID_ATRAC3PAL:
  case AV_CODEC_ID_DST:
  case AV_CODEC_ID_DSD_LSBF:
  case AV_CODEC_ID_DSD_MSBF:
  case AV_CODEC_ID_DSD_LSBF_PLANAR:
  case AV_CODEC_ID_DSD_MSBF_PLANAR:
    return true;
  default:
    return isPcmCodecId(id);
  }
}

float parseGainValue(const std::string &str) {
  try {
    std::string s = str;
    size_t pos = s.find("dB");
    if (pos == std::string::npos) {
      pos = s.find("db");
    }
    if (pos != std::string::npos) {
      s = s.substr(0, pos);
    }
    pos = s.find("LUFS");
    if (pos != std::string::npos) {
      s = s.substr(0, pos);
    }
    const float v = std::stof(s);
    return std::isfinite(v) ? v : 0.0f;
  } catch (...) {
    return 0.0f;
  }
}

uint32_t parseLeadingUint(const std::string &str) {
  try {
    std::string clean = trimAscii(str);
    const size_t slashPos = clean.find('/');
    if (slashPos != std::string::npos) {
      clean = clean.substr(0, slashPos);
    }
    if (clean.empty()) {
      return 0;
    }
    return static_cast<uint32_t>(std::stoul(clean));
  } catch (...) {
    return 0;
  }
}

void readMetadataDict(AVDictionary *dict, ProbedAudioInfo &info) {
  if (!dict) {
    return;
  }

  const AVDictionaryEntry *entry = nullptr;
  while ((entry = av_dict_get(dict, "", entry, AV_DICT_IGNORE_SUFFIX))) {
    if (!entry->key || !entry->value) {
      continue;
    }

    const std::string key = toUpperAscii(entry->key);
    const std::string val = trimAscii(entry->value);
    if (val.empty()) {
      continue;
    }

    if (key == "TITLE") {
      if (info.title.empty()) {
        info.title = val;
      }
    } else if (key == "ARTIST") {
      if (info.artist.empty()) {
        info.artist = val;
      }
    } else if (key == "ALBUM") {
      if (info.album.empty()) {
        info.album = val;
      }
    } else if (key == "ALBUM_ARTIST" || key == "ALBUMARTIST" ||
               key == "ALBUM ARTIST") {
      if (info.albumArtist.empty()) {
        info.albumArtist = val;
      }
    } else if (key == "GENRE") {
      if (info.genre.empty()) {
        info.genre = val;
      }
    } else if (key == "COMMENT" || key == "DESCRIPTION") {
      if (info.comment.empty()) {
        info.comment = val;
      }
    } else if (key == "LYRICS" || key == "UNSYNCEDLYRICS") {
      if (info.lyrics.empty()) {
        info.lyrics = val;
      }
    } else if (key == "DATE" || key == "YEAR" || key == "TYER" ||
               key == "TDRC") {
      if (info.year == 0 && val.size() >= 4) {
        const uint32_t y = parseLeadingUint(val.substr(0, 4));
        if (y >= 1900 && y <= 2100) {
          info.year = y;
        }
      }
    } else if (key == "TRACK" || key == "TRACKNUMBER") {
      if (info.trackNumber == 0) {
        info.trackNumber = parseLeadingUint(val);
      }
    } else if (key == "DISC" || key == "DISCNUMBER") {
      const uint32_t d = parseLeadingUint(val);
      if (d > 0) {
        info.discNumber = d;
      }
    } else if (key == "REPLAYGAIN_TRACK_GAIN") {
      info.replayGainTrackGain = parseGainValue(val);
      info.hasReplayGain = true;
    } else if (key == "REPLAYGAIN_TRACK_PEAK") {
      try {
        info.replayGainTrackPeak = std::stof(val);
      } catch (...) {
      }
    } else if (key == "REPLAYGAIN_ALBUM_GAIN") {
      info.replayGainAlbumGain = parseGainValue(val);
      info.hasReplayGain = true;
    } else if (key == "REPLAYGAIN_ALBUM_PEAK") {
      try {
        info.replayGainAlbumPeak = std::stof(val);
      } catch (...) {
      }
    }
  }
}

void extractAttachedPicFromFormat(AVFormatContext *fmtCtx,
                                  std::vector<uint8_t> &outData) {
  if (!fmtCtx) {
    return;
  }

  for (unsigned int i = 0; i < fmtCtx->nb_streams; ++i) {
    const AVStream *st = fmtCtx->streams[i];
    if (!st || !(st->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
      continue;
    }
    const AVPacket &pkt = st->attached_pic;
    if (pkt.data && pkt.size > 0) {
      outData.assign(pkt.data, pkt.data + pkt.size);
      return;
    }
  }
}

} // namespace

std::string SupportedAudioFormats::normalizeExtension(std::string extension) {
  extension = toLowerAscii(trimAscii(extension));
  if (extension.empty()) {
    return {};
  }
  if (extension.front() != '.') {
    extension.insert(extension.begin(), '.');
  }
  return extension;
}

bool SupportedAudioFormats::isKnownAudioExtension(
    const std::string &extension) {
  const std::string ext = normalizeExtension(extension);
  return !ext.empty() && findFormatSpec(ext) != nullptr;
}

bool SupportedAudioFormats::isExtensionSupported(
    const std::string &extension) {
  const std::string ext = normalizeExtension(extension);
  if (ext.empty()) {
    return false;
  }
  const FormatSpec *spec = findFormatSpec(ext);
  if (!spec) {
    return false;
  }
  return isRuntimeAvailableForSpec(*spec);
}

std::vector<std::string>
SupportedAudioFormats::allSupportedExtensions(bool withDot) {
  std::vector<std::string> result;
  result.reserve(kFormatSpecs.size());
  for (const auto &spec : kFormatSpecs) {
    if (!isRuntimeAvailableForSpec(spec)) {
      continue;
    }
    std::string ext = spec.ext;
    if (!withDot && !ext.empty() && ext.front() == '.') {
      ext.erase(ext.begin());
    }
    result.push_back(std::move(ext));
  }
  return result;
}

std::vector<std::string> SupportedAudioFormats::allFormatFilterGroups() {
  return {
      "FLAC",         "WAV",         "ALAC",      "AIFF",
      "DSD (DSF/DFF)", "MP3",        "AAC",       "M4A",
      "OGG",          "OPUS",        "APE",       "WavPack",
      "MPC",          "WMA",         "TAK / TTA", "MKA / WebM",
      "AC3 / DTS",    "CAF / AU / W64", "Minor / Other"};
}

std::string SupportedAudioFormats::filterGroupForExtension(
    const std::string &extension) {
  const std::string ext = normalizeExtension(extension);
  const FormatSpec *spec = findFormatSpec(ext);
  return spec ? spec->filterGroup : std::string{};
}

std::string SupportedAudioFormats::defaultCodecForExtension(
    const std::string &extension) {
  const std::string ext = normalizeExtension(extension);
  const FormatSpec *spec = findFormatSpec(ext);
  return spec ? spec->defaultCodec : std::string{"PCM"};
}

std::string SupportedAudioFormats::codecNameFromAvCodecId(
    int codecIdInt, const std::string &extension) {
  const auto codecId = static_cast<AVCodecID>(codecIdInt);
  const std::string ext = normalizeExtension(extension);

  switch (codecId) {
  case AV_CODEC_ID_FLAC:
    return "FLAC";
  case AV_CODEC_ID_ALAC:
    return "ALAC";
  case AV_CODEC_ID_WAVPACK:
    return "WAVPACK";
  case AV_CODEC_ID_APE:
    return "APE";
  case AV_CODEC_ID_TAK:
    return "TAK";
  case AV_CODEC_ID_TTA:
    return "TTA";
  case AV_CODEC_ID_SHORTEN:
    return "SHN";
  case AV_CODEC_ID_MLP:
    return "MLP";
  case AV_CODEC_ID_TRUEHD:
    return "TRUEHD";
  case AV_CODEC_ID_DSD_LSBF:
  case AV_CODEC_ID_DSD_MSBF:
  case AV_CODEC_ID_DSD_LSBF_PLANAR:
  case AV_CODEC_ID_DSD_MSBF_PLANAR:
  case AV_CODEC_ID_DST:
    return "DSD";
  case AV_CODEC_ID_MP3:
    return "MP3";
  case AV_CODEC_ID_MP2:
    return "MP2";
  case AV_CODEC_ID_MP1:
    return "MP1";
  case AV_CODEC_ID_AAC:
  case AV_CODEC_ID_AAC_LATM:
    return "AAC";
  case AV_CODEC_ID_OPUS:
    return "OPUS";
  case AV_CODEC_ID_VORBIS:
    return "VORBIS";
  case AV_CODEC_ID_SPEEX:
    return "SPEEX";
  case AV_CODEC_ID_MUSEPACK7:
  case AV_CODEC_ID_MUSEPACK8:
    return "MPC";
  case AV_CODEC_ID_WMAV1:
  case AV_CODEC_ID_WMAV2:
  case AV_CODEC_ID_WMAPRO:
  case AV_CODEC_ID_WMAVOICE:
    return "WMA";
  case AV_CODEC_ID_WMALOSSLESS:
    return "WMA LOSSLESS";
  case AV_CODEC_ID_AC3:
    return "AC3";
  case AV_CODEC_ID_EAC3:
    return "E-AC3";
  case AV_CODEC_ID_DTS:
    return "DTS";
  case AV_CODEC_ID_AMR_NB:
  case AV_CODEC_ID_AMR_WB:
    return "AMR";
  case AV_CODEC_ID_ATRAC1:
  case AV_CODEC_ID_ATRAC3:
  case AV_CODEC_ID_ATRAC3P:
  case AV_CODEC_ID_ATRAC3AL:
  case AV_CODEC_ID_ATRAC3PAL:
  case AV_CODEC_ID_ATRAC9:
    return "ATRAC";
  case AV_CODEC_ID_TWINVQ:
    return "VQF";
  default:
    break;
  }

  if (isPcmCodecId(codecId)) {
    if (ext == ".wav" || ext == ".w64") {
      return "WAV";
    }
    if (ext == ".aiff" || ext == ".aif" || ext == ".aifc") {
      return "AIFF";
    }
    return "PCM";
  }

  const char *avName = avcodec_get_name(codecId);
  if (avName && avName[0] != '\0' && std::strcmp(avName, "none") != 0) {
    return toUpperAscii(avName);
  }
  return defaultCodecForExtension(ext);
}

bool SupportedAudioFormats::probePlayableAudio(const std::string &filePath,
                                                 ProbedAudioInfo &outInfo) {
  outInfo = {};
  if (filePath.empty()) {
    return false;
  }

  std::error_code ec;
  const fs::path p = pathFromUtf8(filePath);
  if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) {
    return false;
  }
  if (fs::file_size(p, ec) == 0 || ec) {
    return false;
  }

  FormatContextGuard fmtGuard;
  if (avformat_open_input(&fmtGuard.ctx, filePath.c_str(), nullptr, nullptr) <
          0 ||
      !fmtGuard.ctx) {
    return false;
  }

  if (avformat_find_stream_info(fmtGuard.ctx, nullptr) < 0) {
    return false;
  }

  AVStream *audioStream = nullptr;
  for (unsigned int i = 0; i < fmtGuard.ctx->nb_streams; ++i) {
    AVStream *st = fmtGuard.ctx->streams[i];
    if (st && st->codecpar && st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
      audioStream = st;
      break;
    }
  }
  if (!audioStream || !audioStream->codecpar) {
    return false;
  }

  const AVCodecParameters *codecPar = audioStream->codecpar;
  const AVCodec *decoder = avcodec_find_decoder(codecPar->codec_id);
  if (!decoder) {
    return false;
  }

  CodecContextGuard codecGuard;
  codecGuard.ctx = avcodec_alloc_context3(decoder);
  if (!codecGuard.ctx || codecGuard.ctx->codec_type != AVMEDIA_TYPE_AUDIO) {
    return false;
  }

  if (avcodec_parameters_to_context(codecGuard.ctx, codecPar) < 0) {
    return false;
  }
  codecGuard.ctx->pkt_timebase = audioStream->time_base;

  if (avcodec_open2(codecGuard.ctx, decoder, nullptr) < 0) {
    return false;
  }

  const AVSampleFormat sampleFmt =
      (codecGuard.ctx->sample_fmt != AV_SAMPLE_FMT_NONE)
          ? codecGuard.ctx->sample_fmt
          : static_cast<AVSampleFormat>(codecPar->format);
  if (!isEngineSampleFormatSupported(sampleFmt)) {
    return false;
  }

  const int rawSampleRate = (codecGuard.ctx->sample_rate > 0)
                                ? codecGuard.ctx->sample_rate
                                : codecPar->sample_rate;
#if LIBAVCODEC_VERSION_INT < AV_VERSION_INT(59, 24, 100)
  const int channels = (codecGuard.ctx->channels > 0)
                           ? codecGuard.ctx->channels
                           : codecPar->channels;
#else
  const int channels = (codecGuard.ctx->ch_layout.nb_channels > 0)
                           ? codecGuard.ctx->ch_layout.nb_channels
                           : codecPar->ch_layout.nb_channels;
#endif

  if (rawSampleRate <= 0 || channels <= 0) {
    return false;
  }

  const std::string ext = p.extension().string();
  const bool dsd = isDsdCodecId(codecPar->codec_id);
  outInfo.isDsd = dsd;
  outInfo.isLossless = isLosslessCodecId(codecPar->codec_id);
  outInfo.codec = codecNameFromAvCodecId(codecPar->codec_id, ext);
  outInfo.channels = static_cast<uint8_t>(std::min(channels, 255));

  if (dsd) {
    // FFmpeg reports DSD sample_rate in 8-bit packed frames/sec (352800 for DSD64).
    const uint64_t rate64 = static_cast<uint64_t>(rawSampleRate);
    outInfo.sampleRate =
        (rate64 <= 2822400ULL) ? static_cast<uint32_t>(rate64 * 8ULL)
                               : static_cast<uint32_t>(rate64);
    outInfo.bitDepth = 1;
  } else {
    outInfo.sampleRate = static_cast<uint32_t>(rawSampleRate);
    int bps = codecPar->bits_per_raw_sample;
    if (bps <= 0) {
      bps = av_get_bits_per_sample(codecPar->codec_id);
    }
    if (bps <= 0 && outInfo.isLossless) {
      bps = av_get_bytes_per_sample(sampleFmt) * 8;
    }
    if (bps <= 0) {
      bps = 16;
    }
    outInfo.bitDepth = static_cast<uint8_t>(std::clamp(bps, 1, 64));
  }

  int64_t br = codecPar->bit_rate > 0 ? codecPar->bit_rate
                                      : fmtGuard.ctx->bit_rate;
  if (br > 0) {
    outInfo.bitrate = static_cast<uint32_t>(br / 1000);
  }

  if (audioStream->duration != AV_NOPTS_VALUE && audioStream->duration > 0) {
    outInfo.durationMs = static_cast<uint64_t>(std::max<int64_t>(
        0, av_rescale_q(audioStream->duration, audioStream->time_base,
                        AVRational{1, 1000})));
  } else if (fmtGuard.ctx->duration != AV_NOPTS_VALUE &&
             fmtGuard.ctx->duration > 0) {
    outInfo.durationMs = static_cast<uint64_t>(std::max<int64_t>(
        0, av_rescale_q(fmtGuard.ctx->duration, AV_TIME_BASE_Q,
                        AVRational{1, 1000})));
  }

  readMetadataDict(audioStream->metadata, outInfo);
  readMetadataDict(fmtGuard.ctx->metadata, outInfo);
  extractAttachedPicFromFormat(fmtGuard.ctx, outInfo.coverArtData);

  outInfo.valid = true;
  return true;
}

bool SupportedAudioFormats::extractAttachedPicture(
    const std::string &filePath, std::vector<uint8_t> &outData) {
  outData.clear();
  if (filePath.empty()) {
    return false;
  }

  std::error_code ec;
  const fs::path p = pathFromUtf8(filePath);
  if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec) ||
      fs::file_size(p, ec) == 0 || ec) {
    return false;
  }

  FormatContextGuard fmtGuard;
  if (avformat_open_input(&fmtGuard.ctx, filePath.c_str(), nullptr, nullptr) <
          0 ||
      !fmtGuard.ctx) {
    return false;
  }
  if (avformat_find_stream_info(fmtGuard.ctx, nullptr) < 0) {
    return false;
  }

  extractAttachedPicFromFormat(fmtGuard.ctx, outData);
  return !outData.empty();
}

} // namespace adapters
