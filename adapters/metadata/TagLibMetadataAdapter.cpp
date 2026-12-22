#include "TagLibMetadataAdapter.hpp"

#include <taglib/aifffile.h>
#include <taglib/apefile.h>
#include <taglib/apetag.h>
#include <taglib/asffile.h>
#include <taglib/asfpicture.h>
#include <taglib/asftag.h>
#include <taglib/attachedpictureframe.h>
#include <taglib/audioproperties.h>
#if __has_include(<taglib/dsdifffile.h>)
#include <taglib/dsdifffile.h>
#define PIC_AUDIO_HAS_TAGLIB_DSDIFF 1
#endif
#if __has_include(<taglib/dsffile.h>)
#include <taglib/dsffile.h>
#define PIC_AUDIO_HAS_TAGLIB_DSF 1
#endif
#include <taglib/fileref.h>
#include <taglib/flacfile.h>
#include <taglib/flacpicture.h>
#include <taglib/id3v2tag.h>
#include <taglib/mp4coverart.h>
#include <taglib/mp4file.h>
#include <taglib/mp4tag.h>
#if __has_include(<taglib/mpcfile.h>)
#include <taglib/mpcfile.h>
#define PIC_AUDIO_HAS_TAGLIB_MPC 1
#endif
#include <taglib/mpegfile.h>
#if __has_include(<taglib/oggflacfile.h>)
#include <taglib/oggflacfile.h>
#define PIC_AUDIO_HAS_TAGLIB_OGGFLAC 1
#endif
#include <taglib/opusfile.h>
#include <taglib/popularimeterframe.h>
#if __has_include(<taglib/speexfile.h>)
#include <taglib/speexfile.h>
#define PIC_AUDIO_HAS_TAGLIB_SPEEX 1
#endif
#include <taglib/tag.h>
#include <taglib/tbytevector.h>
#include <taglib/textidentificationframe.h>
#include <taglib/tfile.h>
#include <taglib/tpropertymap.h>
#if __has_include(<taglib/trueaudiofile.h>)
#include <taglib/trueaudiofile.h>
#define PIC_AUDIO_HAS_TAGLIB_TRUEAUDIO 1
#endif
#include <taglib/unsynchronizedlyricsframe.h>
#include <taglib/vorbisfile.h>
#include <taglib/wavfile.h>
#include <taglib/wavpackfile.h>
#include <taglib/xiphcomment.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

#include "audio/CueSheetParser.hpp"
#include "audio/SupportedAudioFormats.hpp"

namespace fs = std::filesystem;

namespace {

fs::path pathFromUtf8(const std::string &utf8) {
#if defined(_WIN32)
  return fs::path(std::u8string_view(
      reinterpret_cast<const char8_t *>(utf8.data()), utf8.size()));
#else
  return fs::path(utf8);
#endif
}

TagLib::FileName toTagLibFileName(const std::string &utf8) {
#if defined(_WIN32)
  return TagLib::FileName(pathFromUtf8(utf8).c_str());
#else
  return utf8.c_str();
#endif
}

std::string trimString(const std::string &str) {
  auto start = str.find_first_not_of(" \t\r\n");
  if (start == std::string::npos)
    return "";
  auto end = str.find_last_not_of(" \t\r\n");
  return str.substr(start, end - start + 1);
}

bool isUnknownSentinel(const std::string &str) {
  std::string lower = str;
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return (lower.empty() || lower == "unknown" || lower == "unknown artist" ||
          lower == "unknown album" || lower == "unknown genre" ||
          lower == "<unknown>" || lower == "[unknown album]" ||
          lower == "[unknown artist]" || lower == "untitled" ||
          lower == "none" || lower == "n/a" || lower == "??");
}

} // namespace

namespace adapters {

TagLibMetadataAdapter::TagLibMetadataAdapter() = default;

void TagLibMetadataAdapter::setArtworkPriority(bool preferEmbedded) {
  m_preferEmbedded = preferEmbedded;
}

void TagLibMetadataAdapter::setAllowedFilterGroups(
    const std::vector<std::string> &groups) {
  std::lock_guard<std::mutex> lock(m_cacheMutex);
  m_allowedFilterGroups = groups;
}

std::vector<std::string>
TagLibMetadataAdapter::allowedFilterGroups() const {
  std::lock_guard<std::mutex> lock(m_cacheMutex);
  return m_allowedFilterGroups;
}

std::string TagLibMetadataAdapter::stripCueSuffix(const std::string &filePath) {
  auto cuePos = filePath.find("#cue:");
  if (cuePos != std::string::npos) {
    return filePath.substr(0, cuePos);
  }
  return filePath;
}

void TagLibMetadataAdapter::invalidateFolderCacheForFile(
    const std::string &filePath) {
  const std::string clean = stripCueSuffix(filePath);
  const fs::path dir = pathFromUtf8(clean).parent_path();
  const std::string dirKey = dir.lexically_normal().string();
  std::lock_guard<std::mutex> lock(m_cacheMutex);
  m_folderArtCache.erase(dirKey);
}

std::string TagLibMetadataAdapter::toLower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return s;
}

std::string
TagLibMetadataAdapter::getFileExtension(const std::string &filePath) const {
  fs::path p = pathFromUtf8(filePath);
  return toLower(p.extension().string());
}

bool TagLibMetadataAdapter::supportsFormat(const std::string &extension) const {
  const std::string ext = SupportedAudioFormats::normalizeExtension(extension);
  if (ext.empty()) {
    return false;
  }
  if (ext == ".cue") {
    return true;
  }
  if (!SupportedAudioFormats::isExtensionSupported(ext)) {
    return false;
  }

  std::vector<std::string> allowed;
  {
    std::lock_guard<std::mutex> lock(m_cacheMutex);
    allowed = m_allowedFilterGroups;
  }
  if (!allowed.empty()) {
    const std::string group =
        toLower(SupportedAudioFormats::filterGroupForExtension(ext));
    for (const auto &item : allowed) {
      if (toLower(item) == group) {
        return true;
      }
    }
    return false;
  }

  return true;
}

std::string TagLibMetadataAdapter::computeHash(const uint8_t *data,
                                               size_t size) {
  uint64_t hash = 14695981039346656037ULL;
  for (size_t i = 0; i < size; ++i) {
    hash ^= data[i];
    hash *= 1099511628211ULL;
  }
  std::stringstream ss;
  ss << std::hex << std::setw(16) << std::setfill('0') << hash;
  return ss.str();
}

std::string TagLibMetadataAdapter::detectMimeType(const uint8_t *data,
                                                  size_t size) {
  if (size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) {
    return "image/jpeg";
  }
  if (size >= 8 && data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E &&
      data[3] == 0x47 && data[4] == 0x0D && data[5] == 0x0A &&
      data[6] == 0x1A && data[7] == 0x0A) {
    return "image/png";
  }
  if (size >= 12 && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' &&
      data[3] == 'F' && data[8] == 'W' && data[9] == 'E' && data[10] == 'B' &&
      data[11] == 'P') {
    return "image/webp";
  }
  if (size >= 6 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F' &&
      data[3] == '8' && (data[4] == '7' || data[4] == '9') && data[5] == 'a') {
    return "image/gif";
  }
  if (size >= 2 && data[0] == 'B' && data[1] == 'M') {
    return "image/bmp";
  }
  return "image/jpeg";
}

std::optional<core::ExtractedArtwork>
TagLibMetadataAdapter::extractFromId3v2(TagLib::ID3v2::Tag *id3v2) {
  if (!id3v2) {
    return std::nullopt;
  }

  const TagLib::ID3v2::AttachedPictureFrame *selected = nullptr;

  const auto &apicList = id3v2->frameList("APIC");
  for (auto *f : apicList) {
    auto *apic = dynamic_cast<TagLib::ID3v2::AttachedPictureFrame *>(f);
    if (apic && apic->picture().size() > 0) {
      if (apic->type() == TagLib::ID3v2::AttachedPictureFrame::FrontCover) {
        selected = apic;
        break;
      }
      if (!selected) {
        selected = apic;
      }
    }
  }

  if (!selected) {
    const auto &picList = id3v2->frameList("PIC");
    for (auto *f : picList) {
      auto *pic = dynamic_cast<TagLib::ID3v2::AttachedPictureFrame *>(f);
      if (pic && pic->picture().size() > 0) {
        if (pic->type() == TagLib::ID3v2::AttachedPictureFrame::FrontCover) {
          selected = pic;
          break;
        }
        if (!selected) {
          selected = pic;
        }
      }
    }
  }

  if (selected) {
    TagLib::ByteVector picData = selected->picture();
    if (!picData.isEmpty()) {
      core::ExtractedArtwork art;
      art.data.assign(picData.data(), picData.data() + picData.size());
      // Validate actual payload magic bytes instead of trusting container MIME
      art.mimeType = detectMimeType(art.data.data(), art.data.size());
      art.artHash = computeHash(art.data.data(), art.data.size());
      return art;
    }
  }

  return std::nullopt;
}

std::optional<core::ExtractedArtwork>
TagLibMetadataAdapter::extractFromXiphComment(
    TagLib::Ogg::XiphComment *comment) {
  if (!comment) {
    return std::nullopt;
  }

  // TagLib 2.x parses METADATA_BLOCK_PICTURE directly into pictureList()
  const auto &pics = comment->pictureList();
  if (!pics.isEmpty()) {
    const TagLib::FLAC::Picture *selectedPic = nullptr;
    for (const auto *pic : pics) {
      if (pic) {
        TagLib::ByteVector picData = pic->data();
        if (!picData.isEmpty()) {
          if (pic->type() == TagLib::FLAC::Picture::FrontCover) {
            selectedPic = pic;
            break;
          }
          if (!selectedPic) {
            selectedPic = pic;
          }
        }
      }
    }
    if (selectedPic) {
      TagLib::ByteVector picData = selectedPic->data();
      if (!picData.isEmpty()) {
        core::ExtractedArtwork art;
        art.data.assign(picData.data(), picData.data() + picData.size());
        art.mimeType = detectMimeType(art.data.data(), art.data.size());
        art.artHash = computeHash(art.data.data(), art.data.size());
        return art;
      }
    }
  }

  // Fallback for raw base64 Vorbis comment fields (case-insensitive)
  const auto &fieldMap = comment->fieldListMap();
  for (const auto &[key, list] : fieldMap) {
    std::string k = toLower(key.to8Bit(true));
    if (k == "metadata_block_picture") {
      for (const auto &str : list) {
        TagLib::ByteVector b64(str.toCString(true));
        TagLib::ByteVector decoded = TagLib::ByteVector::fromBase64(b64);
        if (decoded.size() > 32) {
          TagLib::FLAC::Picture pic;
          if (pic.parse(decoded)) {
            TagLib::ByteVector picData = pic.data();
            if (!picData.isEmpty()) {
              core::ExtractedArtwork art;
              art.data.assign(picData.data(), picData.data() + picData.size());
              art.mimeType = detectMimeType(art.data.data(), art.data.size());
              art.artHash = computeHash(art.data.data(), art.data.size());
              return art;
            }
          }
        }
      }
    } else if (k == "coverart") {
      for (const auto &str : list) {
        TagLib::ByteVector b64(str.toCString(true));
        TagLib::ByteVector decoded = TagLib::ByteVector::fromBase64(b64);
        if (decoded.size() > 16) {
          core::ExtractedArtwork art;
          art.data.assign(decoded.data(), decoded.data() + decoded.size());
          art.mimeType = detectMimeType(art.data.data(), art.data.size());
          art.artHash = computeHash(art.data.data(), art.data.size());
          return art;
        }
      }
    }
  }

  return std::nullopt;
}

std::optional<core::ExtractedArtwork>
TagLibMetadataAdapter::extractFromApe(TagLib::APE::Tag *apeTag) {
  if (!apeTag) {
    return std::nullopt;
  }
  const auto &items = apeTag->itemListMap();
  const std::vector<std::string> keys = {"Cover Art (Front)", "Cover Art",
                                         "Cover Art (Back)"};
  for (const auto &k : keys) {
    if (items.contains(k.c_str())) {
      const auto &item = items[k.c_str()];
      TagLib::ByteVector val = item.binaryData();
      int nullPos = val.find('\0');
      if (nullPos >= 0 && nullPos + 1 < static_cast<int>(val.size())) {
        core::ExtractedArtwork art;
        const char *dataPtr = val.data() + nullPos + 1;
        size_t dataSize = val.size() - nullPos - 1;
        art.data.assign(dataPtr, dataPtr + dataSize);
        art.mimeType = detectMimeType(art.data.data(), art.data.size());
        art.artHash = computeHash(art.data.data(), art.data.size());
        return art;
      }
    }
  }
  return std::nullopt;
}

std::optional<core::ExtractedArtwork>
TagLibMetadataAdapter::extractEmbeddedArtwork(const std::string &filePath) {
  std::string ext = getFileExtension(filePath);
  const TagLib::FileName tlPath = toTagLibFileName(filePath);

  if (ext == ".flac") {
    TagLib::FLAC::File flacFile(tlPath);
    if (flacFile.isValid()) {
      const auto &pictures = flacFile.pictureList();
      const TagLib::FLAC::Picture *selectedPic = nullptr;
      for (const auto *pic : pictures) {
        if (pic) {
          TagLib::ByteVector picData = pic->data();
          if (!picData.isEmpty()) {
            if (pic->type() == TagLib::FLAC::Picture::FrontCover) {
              selectedPic = pic;
              break;
            }
            if (!selectedPic) {
              selectedPic = pic;
            }
          }
        }
      }
      if (selectedPic) {
        TagLib::ByteVector picData = selectedPic->data();
        if (!picData.isEmpty()) {
          core::ExtractedArtwork art;
          art.data.assign(picData.data(), picData.data() + picData.size());
          // Validate actual payload magic bytes instead of trusting container MIME
          art.mimeType = detectMimeType(art.data.data(), art.data.size());
          art.artHash = computeHash(art.data.data(), art.data.size());
          return art;
        }
      }

      if (flacFile.xiphComment()) {
        auto art = extractFromXiphComment(flacFile.xiphComment());
        if (art)
          return art;
      }

      if (flacFile.ID3v2Tag()) {
        auto art = extractFromId3v2(flacFile.ID3v2Tag());
        if (art)
          return art;
      }
    }
  }

  if (ext == ".mp3" || ext == ".mp2" || ext == ".mp1" || ext == ".mpa") {
    TagLib::MPEG::File mpegFile(tlPath);
    if (mpegFile.isValid()) {
      if (mpegFile.ID3v2Tag()) {
        auto art = extractFromId3v2(mpegFile.ID3v2Tag());
        if (art)
          return art;
      }
      if (mpegFile.APETag()) {
        auto art = extractFromApe(mpegFile.APETag());
        if (art)
          return art;
      }
    }
  }

  if (ext == ".m4a" || ext == ".alac" || ext == ".mp4" || ext == ".m4b" ||
      ext == ".m4r" || ext == ".aac") {
    TagLib::MP4::File mp4File(tlPath);
    if (mp4File.isValid() && mp4File.tag()) {
      auto *mp4Tag = mp4File.tag();
      if (mp4Tag->itemMap().contains("covr")) {
        TagLib::MP4::CoverArtList coverList =
            mp4Tag->itemMap()["covr"].toCoverArtList();
        if (!coverList.isEmpty()) {
          const auto &cover = coverList.front();
          TagLib::ByteVector picData = cover.data();
          if (!picData.isEmpty()) {
            core::ExtractedArtwork art;
            art.data.assign(picData.data(), picData.data() + picData.size());
            art.mimeType = detectMimeType(art.data.data(), art.data.size());
            art.artHash = computeHash(art.data.data(), art.data.size());
            return art;
          }
        }
      }
    }
    if (ext == ".aac") {
      TagLib::MPEG::File mpegFile(tlPath);
      if (mpegFile.isValid() && mpegFile.ID3v2Tag()) {
        auto art = extractFromId3v2(mpegFile.ID3v2Tag());
        if (art)
          return art;
      }
    }
  }

  if (ext == ".wav") {
    TagLib::RIFF::WAV::File wavFile(tlPath);
    if (wavFile.isValid() && wavFile.ID3v2Tag()) {
      auto art = extractFromId3v2(wavFile.ID3v2Tag());
      if (art)
        return art;
    }
  }

  if (ext == ".aiff" || ext == ".aif" || ext == ".aifc") {
    TagLib::RIFF::AIFF::File aiffFile(tlPath);
    if (aiffFile.isValid() && aiffFile.tag()) {
      auto *id3v2 = dynamic_cast<TagLib::ID3v2::Tag *>(aiffFile.tag());
      if (id3v2) {
        auto art = extractFromId3v2(id3v2);
        if (art)
          return art;
      }
    }
  }

  if (ext == ".ogg" || ext == ".oga") {
    TagLib::Ogg::Vorbis::File vorbisFile(tlPath);
    if (vorbisFile.isValid() && vorbisFile.tag()) {
      auto art = extractFromXiphComment(vorbisFile.tag());
      if (art)
        return art;
    }
#if defined(PIC_AUDIO_HAS_TAGLIB_OGGFLAC)
    TagLib::Ogg::FLAC::File oggFlacFile(tlPath);
    if (oggFlacFile.isValid() && oggFlacFile.tag()) {
      auto art = extractFromXiphComment(oggFlacFile.tag());
      if (art)
        return art;
    }
#endif
    TagLib::Ogg::Opus::File opusFile(tlPath);
    if (opusFile.isValid() && opusFile.tag()) {
      auto art = extractFromXiphComment(opusFile.tag());
      if (art)
        return art;
    }
  }

  if (ext == ".opus" || ext == ".spx") {
    TagLib::Ogg::Opus::File opusFile(tlPath);
    if (opusFile.isValid() && opusFile.tag()) {
      auto art = extractFromXiphComment(opusFile.tag());
      if (art)
        return art;
    }
#if defined(PIC_AUDIO_HAS_TAGLIB_SPEEX)
    TagLib::Ogg::Speex::File speexFile(tlPath);
    if (speexFile.isValid() && speexFile.tag()) {
      auto art = extractFromXiphComment(speexFile.tag());
      if (art)
        return art;
    }
#endif
    TagLib::Ogg::Vorbis::File vorbisFile(tlPath);
    if (vorbisFile.isValid() && vorbisFile.tag()) {
      auto art = extractFromXiphComment(vorbisFile.tag());
      if (art)
        return art;
    }
  }

  if (ext == ".dsf") {
#if defined(PIC_AUDIO_HAS_TAGLIB_DSF)
    TagLib::DSF::File dsfFile(tlPath);
    if (dsfFile.isValid() && dsfFile.tag()) {
      auto *id3v2 = dynamic_cast<TagLib::ID3v2::Tag *>(dsfFile.tag());
      if (id3v2) {
        auto art = extractFromId3v2(id3v2);
        if (art)
          return art;
      }
    }
#endif
  }

  if (ext == ".dff") {
#if defined(PIC_AUDIO_HAS_TAGLIB_DSDIFF)
    TagLib::DSDIFF::File dffFile(tlPath);
    if (dffFile.isValid() && dffFile.ID3v2Tag()) {
      auto art = extractFromId3v2(dffFile.ID3v2Tag());
      if (art)
        return art;
    }
#endif
  }

  if (ext == ".ape") {
    TagLib::APE::File apeFile(tlPath);
    if (apeFile.isValid() && apeFile.APETag()) {
      auto art = extractFromApe(apeFile.APETag());
      if (art)
        return art;
    }
  }

  if (ext == ".mpc" || ext == ".mp+" || ext == ".mpp") {
#if defined(PIC_AUDIO_HAS_TAGLIB_MPC)
    TagLib::MPC::File mpcFile(tlPath);
    if (mpcFile.isValid() && mpcFile.APETag()) {
      auto art = extractFromApe(mpcFile.APETag());
      if (art)
        return art;
    }
#endif
  }

  if (ext == ".tta") {
#if defined(PIC_AUDIO_HAS_TAGLIB_TRUEAUDIO)
    TagLib::TrueAudio::File ttaFile(tlPath);
    if (ttaFile.isValid() && ttaFile.ID3v2Tag()) {
      auto art = extractFromId3v2(ttaFile.ID3v2Tag());
      if (art)
        return art;
    }
#endif
  }

  if (ext == ".wv") {
    TagLib::WavPack::File wvFile(tlPath);
    if (wvFile.isValid()) {
      if (wvFile.APETag()) {
        auto art = extractFromApe(wvFile.APETag());
        if (art)
          return art;
      }
    }
  }

  if (ext == ".wma" || ext == ".asf") {
    TagLib::ASF::File asfFile(tlPath);
    if (asfFile.isValid() && asfFile.tag()) {
      auto *asfTag = asfFile.tag();
      const auto &attrMap = asfTag->attributeListMap();
      if (attrMap.contains("WM/Picture")) {
        const auto &attrs = attrMap["WM/Picture"];
        for (const auto &attr : attrs) {
          TagLib::ASF::Picture pic = attr.toPicture();
          TagLib::ByteVector picData = pic.picture();
          if (pic.isValid() && !picData.isEmpty()) {
            core::ExtractedArtwork art;
            art.data.assign(picData.data(), picData.data() + picData.size());
            art.mimeType = detectMimeType(art.data.data(), art.data.size());
            art.artHash = computeHash(art.data.data(), art.data.size());
            return art;
          }
        }
      }
    }
  }

  // Generic FileRef fallback
  TagLib::FileRef fileRef(tlPath);
  if (!fileRef.isNull() && fileRef.file()) {
    auto *id3v2 = dynamic_cast<TagLib::ID3v2::Tag *>(fileRef.file()->tag());
    if (id3v2) {
      auto art = extractFromId3v2(id3v2);
      if (art)
        return art;
    }
  }

  // FFmpeg attached picture fallback (MKA, CAF, DSF/DFF on TagLib 1.x, etc.)
  std::vector<uint8_t> ffmpegArt;
  if (SupportedAudioFormats::extractAttachedPicture(filePath, ffmpegArt) &&
      !ffmpegArt.empty()) {
    core::ExtractedArtwork art;
    art.data = std::move(ffmpegArt);
    art.mimeType = detectMimeType(art.data.data(), art.data.size());
    art.artHash = computeHash(art.data.data(), art.data.size());
    return art;
  }

  return std::nullopt;
}

std::optional<core::ExtractedArtwork>
TagLibMetadataAdapter::findFolderArtwork(const std::string &filePath) {
  fs::path p = pathFromUtf8(filePath);
  fs::path dir = p.parent_path();
  if (!fs::exists(dir) || !fs::is_directory(dir)) {
    return std::nullopt;
  }

  std::string dirKey = dir.lexically_normal().string();
  {
    std::lock_guard<std::mutex> lock(m_cacheMutex);
    auto it = m_folderArtCache.find(dirKey);
    if (it != m_folderArtCache.end()) {
      return it->second;
    }
  }

  std::vector<fs::path> dirsToCheck = {dir};
  std::string dirName = toLower(dir.filename().string());
  if (dirName.find("cd") == 0 || dirName.find("disc") == 0 ||
      dirName.find("disk") == 0) {
    fs::path parent = dir.parent_path();
    if (fs::exists(parent) && fs::is_directory(parent)) {
      dirsToCheck.push_back(parent);
    }
  }

  auto isImageExt = [](const std::string &ext) {
    return ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".webp" ||
           ext == ".bmp" || ext == ".gif" || ext == ".jpe";
  };

  fs::path bestCandidate;
  int bestPriority = 999;

  for (const auto &d : dirsToCheck) {
    try {
      int imageCount = 0;
      fs::path singleImage;

      for (const auto &entry : fs::directory_iterator(
               d, fs::directory_options::skip_permission_denied)) {
        if (!entry.is_regular_file())
          continue;

        std::string ext = toLower(entry.path().extension().string());
        if (!isImageExt(ext))
          continue;

        imageCount++;
        singleImage = entry.path();

        std::string stem = toLower(entry.path().stem().string());
        int priority = 100;

        if (stem == "cover" || stem == "folder" || stem == "front") {
          priority = 1;
        } else if (stem == "album" || stem == "artwork") {
          priority = 2;
        } else if (stem.rfind("cover", 0) == 0 ||
                   stem.rfind("folder", 0) == 0 ||
                   stem.rfind("front", 0) == 0) {
          priority = 3;
        } else if (stem == "albumart" || stem == "albumartsmall" ||
                   stem == "disc" || stem == "cd" || stem == "sleeve") {
          priority = 4;
        } else {
          priority = 50;
        }

        if (priority < bestPriority) {
          bestPriority = priority;
          bestCandidate = entry.path();
        }
      }

      if (bestPriority > 50 && imageCount == 1) {
        bestCandidate = singleImage;
        bestPriority = 10;
      }
    } catch (...) {
    }

    if (bestPriority <= 2) {
      break;
    }
  }

  std::optional<core::ExtractedArtwork> result = std::nullopt;
  if (!bestCandidate.empty() && fs::exists(bestCandidate)) {
    try {
      size_t size = fs::file_size(bestCandidate);
      if (size > 0 && size < 50 * 1024 * 1024) {
        core::ExtractedArtwork art;
        art.data.resize(size);
        std::ifstream ifs(bestCandidate, std::ios::binary);
        if (ifs) {
          ifs.read(reinterpret_cast<char *>(art.data.data()), size);
          if (ifs.gcount() == static_cast<std::streamsize>(size)) {
            art.mimeType = detectMimeType(art.data.data(), art.data.size());
            art.artHash = computeHash(art.data.data(), art.data.size());
            result = art;
          }
        }
      }
    } catch (...) {
    }
  }

  {
    std::lock_guard<std::mutex> lock(m_cacheMutex);
    m_folderArtCache[dirKey] = result;
  }

  return result;
}

std::optional<core::ExtractedArtwork>
TagLibMetadataAdapter::extractArtwork(const std::string &filePath) {
  std::string cleanPath = filePath;
  auto cuePos = cleanPath.find("#cue:");
  if (cuePos != std::string::npos) {
    cleanPath = cleanPath.substr(0, cuePos);
  }

  if (getFileExtension(cleanPath) == ".cue") {
    std::string companion = CueSheetParser::resolveAudioFile(cleanPath);
    const fs::path companionPath = pathFromUtf8(companion);
    if (!companion.empty() && fs::exists(companionPath)) {
      auto companionArt = extractArtwork(companion);
      if (companionArt.has_value() && !companionArt->data.empty()) {
        return companionArt;
      }
    }
    return findFolderArtwork(cleanPath);
  }

  if (!fs::exists(pathFromUtf8(cleanPath))) {
    return std::nullopt;
  }

  if (m_preferEmbedded) {
    auto embeddedArt = extractEmbeddedArtwork(cleanPath);
    if (embeddedArt.has_value() && !embeddedArt->data.empty()) {
      return embeddedArt;
    }
    return findFolderArtwork(cleanPath);
  }

  auto folderArt = findFolderArtwork(cleanPath);
  if (folderArt.has_value() && !folderArt->data.empty()) {
    return folderArt;
  }
  return extractEmbeddedArtwork(cleanPath);
}

std::vector<core::Track>
TagLibMetadataAdapter::extractMultiple(const std::string &filePath) {
  std::string cleanPath = filePath;
  auto cuePos = cleanPath.find("#cue:");
  if (cuePos != std::string::npos) {
    cleanPath = cleanPath.substr(0, cuePos);
  }

  std::string ext = getFileExtension(cleanPath);
  if (ext == ".cue") {
    return CueSheetParser::parseFile(cleanPath);
  }

  auto singleOpt = extract(filePath);
  if (singleOpt.has_value()) {
    return {*singleOpt};
  }
  return {};
}

std::optional<core::Track>
TagLibMetadataAdapter::extract(const std::string &filePath) {
  std::string cleanPath = filePath;
  uint32_t requestedCueTrack = 0;
  auto cuePos = cleanPath.find("#cue:");
  if (cuePos != std::string::npos) {
    try {
      requestedCueTrack =
          static_cast<uint32_t>(std::stoul(cleanPath.substr(cuePos + 5)));
    } catch (...) {
      requestedCueTrack = 0;
    }
    cleanPath = cleanPath.substr(0, cuePos);
  }

  std::string ext = getFileExtension(cleanPath);
  if (ext == ".cue") {
    auto multi = extractMultiple(cleanPath);
    if (!multi.empty()) {
      return multi.front();
    }
    return std::nullopt;
  }

  // If a CUE virtual track was requested, resolve its metadata from the
  // companion .cue file rather than returning whole-album container metadata.
  if (requestedCueTrack > 0) {
    const std::string cuePath = CueSheetParser::findCompanionCueFile(cleanPath);
    if (!cuePath.empty()) {
      auto cueTracks = CueSheetParser::parseFile(cuePath);
      for (const auto &ct : cueTracks) {
        if (ct.trackNumber == requestedCueTrack) {
          return ct;
        }
      }
    }
  }

  const fs::path p = pathFromUtf8(cleanPath);
  std::error_code ec;
  if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) {
    return std::nullopt;
  }

  if (!SupportedAudioFormats::isExtensionSupported(ext)) {
    return std::nullopt;
  }

  ProbedAudioInfo probed;
  if (!SupportedAudioFormats::probePlayableAudio(cleanPath, probed) ||
      !probed.valid) {
    return std::nullopt;
  }

  core::Track track;
  track.filePath = filePath;

  track.title = p.stem().string();
  track.artist = "Unknown Artist";
  track.album = "Unknown Album";
  track.albumArtist = "";
  track.genre = "Unknown Genre";
  track.fileSizeBytes = fs::file_size(p, ec);

  auto lastWriteTime = fs::last_write_time(p, ec);
  if (!ec) {
    auto sctp =
        std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            lastWriteTime - fs::file_time_type::clock::now() +
            std::chrono::system_clock::now());
    track.dateAdded = std::chrono::duration_cast<std::chrono::seconds>(
                          sctp.time_since_epoch())
                          .count();
  }

  // Baseline audio properties and codec from FFmpeg playability probe
  track.codec = !probed.codec.empty()
                    ? probed.codec
                    : SupportedAudioFormats::defaultCodecForExtension(ext);
  track.sampleRate = probed.sampleRate;
  track.bitDepth = probed.bitDepth;
  track.channels = probed.channels;
  track.bitrate = probed.bitrate;
  track.durationMs = probed.durationMs;

  const TagLib::FileName tlPath = toTagLibFileName(cleanPath);
  TagLib::FileRef fileRef(tlPath);
  if (!fileRef.isNull() && fileRef.tag()) {
    auto *tag = fileRef.tag();
    if (!tag->title().isEmpty())
      track.title = tag->title().to8Bit(true);
    if (!tag->artist().isEmpty())
      track.artist = tag->artist().to8Bit(true);
    if (!tag->album().isEmpty())
      track.album = tag->album().to8Bit(true);
    if (!tag->genre().isEmpty())
      track.genre = tag->genre().to8Bit(true);
    if (!tag->comment().isEmpty())
      track.comment = tag->comment().to8Bit(true);
    if (tag->year() > 0)
      track.year = tag->year();
    if (tag->track() > 0)
      track.trackNumber = tag->track();

    if (fileRef.audioProperties()) {
      auto *props = fileRef.audioProperties();
      if (props->sampleRate() > 0 && !probed.isDsd)
        track.sampleRate = props->sampleRate();
      if (props->channels() > 0)
        track.channels = props->channels();
      if (props->bitrate() > 0)
        track.bitrate = props->bitrate();
      if (props->lengthInMilliseconds() > 0)
        track.durationMs = props->lengthInMilliseconds();
    }
  }

  // Specialized bit depth and container inspection
  if (ext == ".flac") {
    TagLib::FLAC::File flacFile(tlPath);
    if (flacFile.isValid() && flacFile.audioProperties()) {
      auto *props = flacFile.audioProperties();
      if (props->sampleRate() > 0)
        track.sampleRate = props->sampleRate();
      if (props->bitsPerSample() > 0)
        track.bitDepth = props->bitsPerSample();
      if (props->channels() > 0)
        track.channels = props->channels();
      if (props->bitrate() > 0)
        track.bitrate = props->bitrate();
      if (props->lengthInMilliseconds() > 0)
        track.durationMs = props->lengthInMilliseconds();
    }
  } else if (ext == ".wav") {
    TagLib::RIFF::WAV::File wavFile(tlPath);
    if (wavFile.isValid() && wavFile.audioProperties()) {
      auto *props = wavFile.audioProperties();
      if (props->sampleRate() > 0)
        track.sampleRate = props->sampleRate();
      if (props->bitsPerSample() > 0)
        track.bitDepth = props->bitsPerSample();
      if (props->channels() > 0)
        track.channels = props->channels();
      if (props->bitrate() > 0)
        track.bitrate = props->bitrate();
      if (props->lengthInMilliseconds() > 0)
        track.durationMs = props->lengthInMilliseconds();
    }
  } else if (ext == ".aiff" || ext == ".aif" || ext == ".aifc") {
    TagLib::RIFF::AIFF::File aiffFile(tlPath);
    if (aiffFile.isValid() && aiffFile.audioProperties()) {
      auto *props = aiffFile.audioProperties();
      if (props->sampleRate() > 0)
        track.sampleRate = props->sampleRate();
      if (props->bitsPerSample() > 0)
        track.bitDepth = props->bitsPerSample();
      if (props->channels() > 0)
        track.channels = props->channels();
      if (props->bitrate() > 0)
        track.bitrate = props->bitrate();
      if (props->lengthInMilliseconds() > 0)
        track.durationMs = props->lengthInMilliseconds();
    }
  } else if (ext == ".m4a" || ext == ".alac" || ext == ".mp4" ||
             ext == ".m4b" || ext == ".m4r") {
    TagLib::MP4::File mp4File(tlPath);
    if (mp4File.isValid() && mp4File.audioProperties()) {
      auto *props = mp4File.audioProperties();
      if (props->sampleRate() > 0)
        track.sampleRate = props->sampleRate();
      if (props->bitsPerSample() > 0)
        track.bitDepth = props->bitsPerSample();
      if (props->channels() > 0)
        track.channels = props->channels();
      if (props->bitrate() > 0)
        track.bitrate = props->bitrate();
      if (props->lengthInMilliseconds() > 0)
        track.durationMs = props->lengthInMilliseconds();
    }
  } else if (ext == ".wv") {
    TagLib::WavPack::File wvFile(tlPath);
    if (wvFile.isValid() && wvFile.audioProperties()) {
      auto *props = wvFile.audioProperties();
      if (props->sampleRate() > 0)
        track.sampleRate = props->sampleRate();
      if (props->bitsPerSample() > 0)
        track.bitDepth = props->bitsPerSample();
      if (props->channels() > 0)
        track.channels = props->channels();
      if (props->bitrate() > 0)
        track.bitrate = props->bitrate();
      if (props->lengthInMilliseconds() > 0)
        track.durationMs = props->lengthInMilliseconds();
    }
  } else if (ext == ".ape") {
    TagLib::APE::File apeFile(tlPath);
    if (apeFile.isValid() && apeFile.audioProperties()) {
      auto *props = apeFile.audioProperties();
      if (props->sampleRate() > 0)
        track.sampleRate = props->sampleRate();
      if (props->bitsPerSample() > 0)
        track.bitDepth = props->bitsPerSample();
      if (props->channels() > 0)
        track.channels = props->channels();
      if (props->bitrate() > 0)
        track.bitrate = props->bitrate();
      if (props->lengthInMilliseconds() > 0)
        track.durationMs = props->lengthInMilliseconds();
    }
#if defined(PIC_AUDIO_HAS_TAGLIB_TRUEAUDIO)
  } else if (ext == ".tta") {
    TagLib::TrueAudio::File ttaFile(tlPath);
    if (ttaFile.isValid() && ttaFile.audioProperties()) {
      auto *props = ttaFile.audioProperties();
      if (props->sampleRate() > 0)
        track.sampleRate = props->sampleRate();
      if (props->bitsPerSample() > 0)
        track.bitDepth = props->bitsPerSample();
      if (props->channels() > 0)
        track.channels = props->channels();
      if (props->bitrate() > 0)
        track.bitrate = props->bitrate();
      if (props->lengthInMilliseconds() > 0)
        track.durationMs = props->lengthInMilliseconds();
    }
#endif
#if defined(PIC_AUDIO_HAS_TAGLIB_DSF)
  } else if (ext == ".dsf") {
    TagLib::DSF::File dsfFile(tlPath);
    if (dsfFile.isValid() && dsfFile.audioProperties()) {
      auto *props = dsfFile.audioProperties();
      if (props->sampleRate() > 0)
        track.sampleRate = props->sampleRate();
      track.bitDepth = props->bitsPerSample() > 0 ? props->bitsPerSample() : 1;
      if (props->channels() > 0)
        track.channels = props->channels();
      if (props->bitrate() > 0)
        track.bitrate = props->bitrate();
      if (props->lengthInMilliseconds() > 0)
        track.durationMs = props->lengthInMilliseconds();
    }
#endif
  }

  // Extract album artist and disc number from TagLib PropertyMap
  if (!fileRef.isNull() && fileRef.file()) {
    auto props = fileRef.file()->properties();

    if (props.contains("ALBUMARTIST") && !props["ALBUMARTIST"].isEmpty()) {
      track.albumArtist = props["ALBUMARTIST"].front().to8Bit(true);
    } else if (props.contains("ALBUM ARTIST") &&
               !props["ALBUM ARTIST"].isEmpty()) {
      track.albumArtist = props["ALBUM ARTIST"].front().to8Bit(true);
    } else if (props.contains("ALBUM_ARTIST") &&
               !props["ALBUM_ARTIST"].isEmpty()) {
      track.albumArtist = props["ALBUM_ARTIST"].front().to8Bit(true);
    } else if (props.contains("ENSEMBLE") && !props["ENSEMBLE"].isEmpty()) {
      track.albumArtist = props["ENSEMBLE"].front().to8Bit(true);
    }

    if (track.albumArtist.empty() && props.contains("COMPILATION") &&
        !props["COMPILATION"].isEmpty()) {
      std::string comp = props["COMPILATION"].front().to8Bit(true);
      if (comp == "1" || comp == "true") {
        track.albumArtist = "Various Artists";
      }
    }

    if (props.contains("DISCNUMBER") && !props["DISCNUMBER"].isEmpty()) {
      try {
        std::string dStr = props["DISCNUMBER"].front().to8Bit(true);
        size_t slashPos = dStr.find('/');
        if (slashPos != std::string::npos) {
          dStr = dStr.substr(0, slashPos);
        }
        track.discNumber = static_cast<uint32_t>(std::stoul(dStr));
      } catch (...) {
      }
    }

    // ReplayGain 2.0 & EBU R128 loudness tags
    auto parseGainValue = [](const std::string &str) -> float {
      try {
        std::string s = str;
        size_t dbPos = s.find("dB");
        if (dbPos == std::string::npos)
          dbPos = s.find("db");
        if (dbPos != std::string::npos)
          s = s.substr(0, dbPos);
        size_t lufsPos = s.find("LUFS");
        if (lufsPos != std::string::npos)
          s = s.substr(0, lufsPos);
        return std::stof(s);
      } catch (...) {
        return 0.0f;
      }
    };

    if (props.contains("REPLAYGAIN_TRACK_GAIN") &&
        !props["REPLAYGAIN_TRACK_GAIN"].isEmpty()) {
      track.replayGainTrackGain =
          parseGainValue(props["REPLAYGAIN_TRACK_GAIN"].front().to8Bit(true));
      track.hasReplayGain = true;
    } else if (props.contains("R128_TRACK_GAIN") &&
               !props["R128_TRACK_GAIN"].isEmpty()) {
      track.replayGainTrackGain =
          parseGainValue(props["R128_TRACK_GAIN"].front().to8Bit(true));
      track.hasReplayGain = true;
    }

    if (props.contains("REPLAYGAIN_TRACK_PEAK") &&
        !props["REPLAYGAIN_TRACK_PEAK"].isEmpty()) {
      try {
        track.replayGainTrackPeak =
            std::stof(props["REPLAYGAIN_TRACK_PEAK"].front().to8Bit(true));
      } catch (...) {
      }
    }

    if (props.contains("REPLAYGAIN_ALBUM_GAIN") &&
        !props["REPLAYGAIN_ALBUM_GAIN"].isEmpty()) {
      track.replayGainAlbumGain =
          parseGainValue(props["REPLAYGAIN_ALBUM_GAIN"].front().to8Bit(true));
      track.hasReplayGain = true;
    } else if (props.contains("R128_ALBUM_GAIN") &&
               !props["R128_ALBUM_GAIN"].isEmpty()) {
      track.replayGainAlbumGain =
          parseGainValue(props["R128_ALBUM_GAIN"].front().to8Bit(true));
      track.hasReplayGain = true;
    }

    if (props.contains("REPLAYGAIN_ALBUM_PEAK") &&
        !props["REPLAYGAIN_ALBUM_PEAK"].isEmpty()) {
      try {
        track.replayGainAlbumPeak =
            std::stof(props["REPLAYGAIN_ALBUM_PEAK"].front().to8Bit(true));
      } catch (...) {
      }
    }
  }

  // Fallback to container-specific album artist if PropertyMap did not have it
  if (track.albumArtist.empty()) {
    if (ext == ".mp3" || ext == ".mp2" || ext == ".mp1" || ext == ".mpa") {
      TagLib::MPEG::File mpegFile(tlPath);
      if (mpegFile.isValid() && mpegFile.ID3v2Tag()) {
        auto *id3v2 = mpegFile.ID3v2Tag();
        const auto &frames = id3v2->frameList("TPE2");
        if (!frames.isEmpty()) {
          track.albumArtist = frames.front()->toString().to8Bit(true);
        }
      }
    } else if (ext == ".m4a" || ext == ".alac" || ext == ".mp4" ||
               ext == ".m4b" || ext == ".m4r") {
      TagLib::MP4::File mp4File(tlPath);
      if (mp4File.isValid() && mp4File.tag()) {
        auto *mp4Tag = mp4File.tag();
        if (mp4Tag->itemMap().contains("aART")) {
          auto strList = mp4Tag->itemMap()["aART"].toStringList();
          if (!strList.isEmpty()) {
            track.albumArtist = strList.front().to8Bit(true);
          }
        }
      }
    }
  }

  // Fall back to FFmpeg container/stream metadata where TagLib missed fields
  if ((fileRef.isNull() || isUnknownSentinel(track.title) ||
       track.title == p.stem().string()) &&
      !probed.title.empty()) {
    track.title = probed.title;
  }
  if (isUnknownSentinel(track.artist) && !probed.artist.empty()) {
    track.artist = probed.artist;
  }
  if (isUnknownSentinel(track.album) && !probed.album.empty()) {
    track.album = probed.album;
  }
  if (track.albumArtist.empty() && !probed.albumArtist.empty()) {
    track.albumArtist = probed.albumArtist;
  }
  if (isUnknownSentinel(track.genre) && !probed.genre.empty()) {
    track.genre = probed.genre;
  }
  if (track.comment.empty() && !probed.comment.empty()) {
    track.comment = probed.comment;
  }
  if (track.year == 0 && probed.year > 0) {
    track.year = probed.year;
  }
  if (track.trackNumber == 0 && probed.trackNumber > 0) {
    track.trackNumber = probed.trackNumber;
  }
  if (track.discNumber <= 1 && probed.discNumber > 1) {
    track.discNumber = probed.discNumber;
  }
  if (!track.hasReplayGain && probed.hasReplayGain) {
    track.replayGainTrackGain = probed.replayGainTrackGain;
    track.replayGainTrackPeak = probed.replayGainTrackPeak;
    track.replayGainAlbumGain = probed.replayGainAlbumGain;
    track.replayGainAlbumPeak = probed.replayGainAlbumPeak;
    track.hasReplayGain = true;
  }

  // Normalize string tags and sanitize unknowns
  track.title = trimString(track.title);
  if (track.title.empty() || isUnknownSentinel(track.title)) {
    track.title = p.stem().string();
    if (track.title.empty()) {
      track.title = "Untitled Track";
    }
  }

  track.artist = trimString(track.artist);
  if (track.artist.empty() || isUnknownSentinel(track.artist)) {
    track.artist = core::Track::UNKNOWN_ARTIST;
  }

  track.album = trimString(track.album);
  if (track.album.empty() || isUnknownSentinel(track.album)) {
    track.album = core::Track::UNKNOWN_ALBUM;
  }

  track.albumArtist = trimString(track.albumArtist);
  if (isUnknownSentinel(track.albumArtist)) {
    track.albumArtist.clear();
  }

  track.genre = trimString(track.genre);
  if (track.genre.empty() || isUnknownSentinel(track.genre)) {
    track.genre = core::Track::UNKNOWN_GENRE;
  }

  if (track.year < 1900 || track.year > 2100) {
    track.year = 0;
  }

  // Artwork extraction
  auto artOpt = extractArtwork(cleanPath);
  if (artOpt.has_value() && !artOpt->artHash.empty()) {
    track.artHash = artOpt->artHash;
  }

  track.id =
      "trk_" + computeHash(reinterpret_cast<const uint8_t *>(filePath.data()),
                           filePath.size());
  return track;
}

std::string TagLibMetadataAdapter::extractLyrics(const std::string &filePath) {
  std::string cleanPath = filePath;
  auto cuePos = cleanPath.find("#cue:");
  if (cuePos != std::string::npos) {
    cleanPath = cleanPath.substr(0, cuePos);
  }

  if (!fs::exists(pathFromUtf8(cleanPath))) {
    return "";
  }

  const TagLib::FileName tlPath = toTagLibFileName(cleanPath);
  TagLib::FileRef fileRef(tlPath);
  if (!fileRef.isNull() && fileRef.file()) {
    auto props = fileRef.file()->properties();
    if (props.contains("LYRICS") && !props["LYRICS"].isEmpty()) {
      return props["LYRICS"].front().to8Bit(true);
    }
    if (props.contains("UNSYNCEDLYRICS") &&
        !props["UNSYNCEDLYRICS"].isEmpty()) {
      return props["UNSYNCEDLYRICS"].front().to8Bit(true);
    }
  }

  auto readUslt = [](TagLib::ID3v2::Tag *id3v2) -> std::string {
    if (!id3v2) {
      return "";
    }
    const auto &frames = id3v2->frameList("USLT");
    if (!frames.isEmpty()) {
      auto *uslt = dynamic_cast<TagLib::ID3v2::UnsynchronizedLyricsFrame *>(
          frames.front());
      if (uslt) {
        return uslt->text().to8Bit(true);
      }
    }
    return "";
  };

  std::string ext = getFileExtension(cleanPath);
  if (ext == ".mp3" || ext == ".mp2" || ext == ".mp1" || ext == ".mpa") {
    TagLib::MPEG::File mpegFile(tlPath);
    if (mpegFile.isValid()) {
      std::string res = readUslt(mpegFile.ID3v2Tag());
      if (!res.empty())
        return res;
    }
  } else if (ext == ".wav") {
    TagLib::RIFF::WAV::File wavFile(tlPath);
    if (wavFile.isValid() && wavFile.hasID3v2Tag()) {
      std::string res = readUslt(wavFile.ID3v2Tag());
      if (!res.empty())
        return res;
    }
  } else if (ext == ".aiff" || ext == ".aif" || ext == ".aifc") {
    TagLib::RIFF::AIFF::File aiffFile(tlPath);
    if (aiffFile.isValid() && aiffFile.hasID3v2Tag()) {
      std::string res =
          readUslt(dynamic_cast<TagLib::ID3v2::Tag *>(aiffFile.tag()));
      if (!res.empty())
        return res;
    }
  } else if (ext == ".flac") {
    TagLib::FLAC::File flacFile(tlPath);
    if (flacFile.isValid() && flacFile.xiphComment()) {
      const auto &map = flacFile.xiphComment()->fieldListMap();
      if (map.contains("LYRICS") && !map["LYRICS"].isEmpty()) {
        return map["LYRICS"].front().to8Bit(true);
      }
      if (map.contains("UNSYNCEDLYRICS") && !map["UNSYNCEDLYRICS"].isEmpty()) {
        return map["UNSYNCEDLYRICS"].front().to8Bit(true);
      }
    }
  }

  ProbedAudioInfo probed;
  if (SupportedAudioFormats::probePlayableAudio(cleanPath, probed) &&
      !probed.lyrics.empty()) {
    return probed.lyrics;
  }

  return "";
}

namespace {

bool copyForAtomicEdit(const fs::path &srcPath, const std::string &cleanPath,
                       std::string &outTempPath, fs::path &outTmpFsPath,
                       std::string *outError) {
  std::error_code ec;
  if (!fs::exists(srcPath, ec) || !fs::is_regular_file(srcPath, ec)) {
    if (outError)
      *outError = "Audio file not found.";
    return false;
  }

  const auto perms = fs::status(srcPath, ec).permissions();
  if (!ec && (perms & fs::perms::owner_write) == fs::perms::none &&
      (perms & fs::perms::group_write) == fs::perms::none &&
      (perms & fs::perms::others_write) == fs::perms::none) {
    if (outError)
      *outError = "Audio file is read-only.";
    return false;
  }
  ec.clear();

  outTempPath = cleanPath + ".picaudio_tmp";
  outTmpFsPath = pathFromUtf8(outTempPath);
  fs::copy_file(srcPath, outTmpFsPath, fs::copy_options::overwrite_existing,
                ec);
  if (ec) {
    if (outError)
      *outError = "Failed to create temporary file: " + ec.message();
    return false;
  }
  return true;
}

bool finalizeAtomicEdit(const fs::path &tmpFsPath, const fs::path &srcPath,
                        std::string *outError) {
  std::error_code ec;
  const auto sz = fs::file_size(tmpFsPath, ec);
  if (ec || sz == 0) {
    fs::remove(tmpFsPath, ec);
    if (outError)
      *outError = "Modified file was empty or unreadable; original preserved.";
    return false;
  }

  fs::rename(tmpFsPath, srcPath, ec);
  if (ec) {
#if defined(_WIN32)
    fs::remove(srcPath, ec);
    ec.clear();
    fs::rename(tmpFsPath, srcPath, ec);
#endif
  }
  if (ec) {
    fs::remove(tmpFsPath, ec);
    if (outError)
      *outError = "Failed to replace audio file: " + ec.message();
    return false;
  }
  return true;
}

void setId3v2Picture(TagLib::ID3v2::Tag *id3v2,
                     const std::vector<uint8_t> &imageData,
                     const std::string &mimeType) {
  auto frames = id3v2->frameList("APIC");
  for (auto *f : frames) {
    id3v2->removeFrame(f);
  }
  auto *apic = new TagLib::ID3v2::AttachedPictureFrame();
  apic->setMimeType(TagLib::String(mimeType, TagLib::String::UTF8));
  apic->setType(TagLib::ID3v2::AttachedPictureFrame::FrontCover);
  apic->setPicture(TagLib::ByteVector(
      reinterpret_cast<const char *>(imageData.data()), imageData.size()));
  id3v2->addFrame(apic);
}

bool clearId3v2Pictures(TagLib::ID3v2::Tag *id3v2) {
  if (!id3v2) {
    return false;
  }
  auto frames = id3v2->frameList("APIC");
  for (auto *f : frames) {
    id3v2->removeFrame(f);
  }
  auto picFrames = id3v2->frameList("PIC");
  for (auto *f : picFrames) {
    id3v2->removeFrame(f);
  }
  return true;
}

void clearRawXiphPictureFields(TagLib::Ogg::XiphComment *xiph) {
  if (!xiph) {
    return;
  }
  std::vector<TagLib::String> keysToRemove;
  for (const auto &[k, _] : xiph->fieldListMap()) {
    std::string lower = k.to8Bit(true);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    if (lower == "metadata_block_picture" || lower == "coverart" ||
        lower == "coverartmime") {
      keysToRemove.push_back(k);
    }
  }
  for (const auto &k : keysToRemove) {
    xiph->removeFields(k);
  }
}

void setXiphPicture(TagLib::Ogg::XiphComment *xiph,
                    const std::vector<uint8_t> &imageData,
                    const std::string &mimeType) {
  xiph->removeAllPictures();
  clearRawXiphPictureFields(xiph);
  auto *pic = new TagLib::FLAC::Picture();
  pic->setData(TagLib::ByteVector(
      reinterpret_cast<const char *>(imageData.data()), imageData.size()));
  pic->setType(TagLib::FLAC::Picture::FrontCover);
  pic->setMimeType(TagLib::String(mimeType, TagLib::String::UTF8));
  xiph->addPicture(pic);
}

std::string extensionForMime(const std::string &mimeType) {
  if (mimeType == "image/png")
    return "png";
  if (mimeType == "image/webp")
    return "webp";
  if (mimeType == "image/gif")
    return "gif";
  if (mimeType == "image/bmp")
    return "bmp";
  return "jpg";
}

void setApePicture(TagLib::APE::Tag *ape,
                   const std::vector<uint8_t> &imageData,
                   const std::string &mimeType) {
  ape->removeItem("Cover Art (Front)");
  ape->removeItem("Cover Art");
  const std::string header = "cover." + extensionForMime(mimeType);
  TagLib::ByteVector blob(header.c_str(), header.size());
  blob.append('\0');
  blob.append(TagLib::ByteVector(
      reinterpret_cast<const char *>(imageData.data()), imageData.size()));
  TagLib::APE::Item item("Cover Art (Front)", blob, true);
  item.setType(TagLib::APE::Item::Binary);
  ape->setItem("Cover Art (Front)", item);
}

} // namespace

bool TagLibMetadataAdapter::writeTags(
    const std::string &filePath,
    const std::unordered_map<std::string, std::string> &tags,
    std::string *outError) {
  if (filePath.find("#cue:") != std::string::npos) {
    if (outError) {
      *outError = "CUE virtual track tags cannot overwrite the single-image "
                  "container file directly.";
    }
    return false;
  }

  const fs::path srcPath = pathFromUtf8(filePath);
  std::string tempPath;
  fs::path tmpFsPath;
  if (!copyForAtomicEdit(srcPath, filePath, tempPath, tmpFsPath, outError)) {
    return false;
  }

  bool ok = false;
  const std::string ext = getFileExtension(filePath);
  const TagLib::FileName tlTempPath = toTagLibFileName(tempPath);

  auto parseNonNegInt = [](const std::string &s) -> int {
    if (s.empty())
      return 0;
    try {
      int v = std::stoi(s);
      return v > 0 ? v : 0;
    } catch (...) {
      return 0;
    }
  };

  auto applyToFile = [&](TagLib::File *file) {
    TagLib::PropertyMap props = file->properties();

    auto updateProp = [&](const std::string &key, const std::string &propName) {
      auto it = tags.find(key);
      if (it == tags.end())
        return;
      if (it->second.empty() ||
          ((propName == "DATE" || propName == "TRACKNUMBER" ||
            propName == "DISCNUMBER") &&
           parseNonNegInt(it->second) == 0)) {
        props.erase(propName.c_str());
      } else {
        TagLib::StringList list;
        list.append(TagLib::String(it->second, TagLib::String::UTF8));
        props.replace(propName.c_str(), list);
      }
    };

    updateProp("title", "TITLE");
    updateProp("artist", "ARTIST");
    updateProp("album", "ALBUM");
    updateProp("albumArtist", "ALBUMARTIST");
    updateProp("genre", "GENRE");
    updateProp("year", "DATE");
    updateProp("trackNumber", "TRACKNUMBER");
    updateProp("discNumber", "DISCNUMBER");
    updateProp("comment", "COMMENT");

    file->setProperties(props);

    if (file->tag()) {
      auto it = tags.find("title");
      if (it != tags.end())
        file->tag()->setTitle(TagLib::String(it->second, TagLib::String::UTF8));
      it = tags.find("artist");
      if (it != tags.end())
        file->tag()->setArtist(TagLib::String(it->second, TagLib::String::UTF8));
      it = tags.find("album");
      if (it != tags.end())
        file->tag()->setAlbum(TagLib::String(it->second, TagLib::String::UTF8));
      it = tags.find("genre");
      if (it != tags.end())
        file->tag()->setGenre(TagLib::String(it->second, TagLib::String::UTF8));
      it = tags.find("year");
      if (it != tags.end())
        file->tag()->setYear(static_cast<unsigned int>(parseNonNegInt(it->second)));
      it = tags.find("trackNumber");
      if (it != tags.end())
        file->tag()->setTrack(static_cast<unsigned int>(parseNonNegInt(it->second)));
      it = tags.find("comment");
      if (it != tags.end())
        file->tag()->setComment(TagLib::String(it->second, TagLib::String::UTF8));
    }

    // Write container-specific album artist frames reliably
    auto aaIt = tags.find("albumArtist");
    if (aaIt != tags.end()) {
      if (auto *id3 = dynamic_cast<TagLib::ID3v2::Tag *>(file->tag())) {
        id3->removeFrames("TPE2");
        if (!aaIt->second.empty()) {
          auto *frame = new TagLib::ID3v2::TextIdentificationFrame(
              "TPE2", TagLib::String::UTF8);
          frame->setText(TagLib::String(aaIt->second, TagLib::String::UTF8));
          id3->addFrame(frame);
        }
      }
    }
  };

  {
    if (ext == ".wav") {
      TagLib::RIFF::WAV::File wavFile(tlTempPath);
      if (wavFile.isValid()) {
        applyToFile(&wavFile);
        ok = wavFile.save();
      }
    } else if (ext == ".aiff" || ext == ".aif" || ext == ".aifc") {
      TagLib::RIFF::AIFF::File aiffFile(tlTempPath);
      if (aiffFile.isValid()) {
        applyToFile(&aiffFile);
        ok = aiffFile.save();
      }
    } else if (ext == ".mp3" || ext == ".mp2" || ext == ".mp1" ||
               ext == ".mpa") {
      TagLib::MPEG::File mpegFile(tlTempPath);
      if (mpegFile.isValid()) {
        applyToFile(&mpegFile);
        auto aaIt = tags.find("albumArtist");
        if (aaIt != tags.end() && mpegFile.ID3v2Tag(true)) {
          auto *id3 = mpegFile.ID3v2Tag(true);
          id3->removeFrames("TPE2");
          if (!aaIt->second.empty()) {
            auto *frame = new TagLib::ID3v2::TextIdentificationFrame(
                "TPE2", TagLib::String::UTF8);
            frame->setText(TagLib::String(aaIt->second, TagLib::String::UTF8));
            id3->addFrame(frame);
          }
        }
        ok = mpegFile.save();
      }
    } else if (ext == ".m4a" || ext == ".mp4" || ext == ".alac" ||
               ext == ".m4b" || ext == ".m4r") {
      TagLib::MP4::File mp4File(tlTempPath);
      if (mp4File.isValid() && mp4File.tag()) {
        applyToFile(&mp4File);
        auto aaIt = tags.find("albumArtist");
        if (aaIt != tags.end()) {
          if (aaIt->second.empty()) {
            mp4File.tag()->removeItem("aART");
          } else {
            mp4File.tag()->setItem(
                "aART",
                TagLib::StringList(
                    TagLib::String(aaIt->second, TagLib::String::UTF8)));
          }
        }
        ok = mp4File.save();
      }
    } else {
      TagLib::FileRef f(tlTempPath);
      if (!f.isNull() && f.file() && f.file()->isValid()) {
        applyToFile(f.file());
        ok = f.file()->save();
      }
    }
  }

  if (!ok) {
    std::error_code rmEc;
    fs::remove(tmpFsPath, rmEc);
    if (outError && outError->empty()) {
      *outError = "TagLib failed to save tags for format '" + ext + "'.";
    }
    return false;
  }

  return finalizeAtomicEdit(tmpFsPath, srcPath, outError);
}

bool TagLibMetadataAdapter::writeRating(const std::string &filePath, int rating,
                                        std::string *outError) {
  const std::string cleanPath = stripCueSuffix(filePath);
  const fs::path srcPath = pathFromUtf8(cleanPath);
  std::string tempPath;
  fs::path tmpFsPath;
  if (!copyForAtomicEdit(srcPath, cleanPath, tempPath, tmpFsPath, outError)) {
    return false;
  }

  bool ok = false;
  const std::string ext = getFileExtension(cleanPath);
  const TagLib::FileName tlTempPath = toTagLibFileName(tempPath);

  auto setId3v2Popm = [&](TagLib::ID3v2::Tag *id3v2) {
    int popmRating = 0;
    switch (rating) {
    case 1:
      popmRating = 1;
      break;
    case 2:
      popmRating = 64;
      break;
    case 3:
      popmRating = 128;
      break;
    case 4:
      popmRating = 196;
      break;
    case 5:
      popmRating = 255;
      break;
    default:
      popmRating = 0;
      break;
    }

    auto frames = id3v2->frameList("POPM");
    for (auto *f : frames) {
      id3v2->removeFrame(f);
    }

    if (popmRating > 0) {
      auto *popm = new TagLib::ID3v2::PopularimeterFrame();
      popm->setEmail("picaudio@local");
      popm->setRating(popmRating);
      popm->setCounter(0);
      id3v2->addFrame(popm);
    }
  };

  if (ext == ".mp3" || ext == ".mp2" || ext == ".mp1" || ext == ".mpa") {
    TagLib::MPEG::File mpegFile(tlTempPath);
    if (mpegFile.isValid() && mpegFile.ID3v2Tag(true)) {
      setId3v2Popm(mpegFile.ID3v2Tag(true));
      ok = mpegFile.save();
    }
  } else if (ext == ".wav") {
    TagLib::RIFF::WAV::File wavFile(tlTempPath);
    if (wavFile.isValid() && wavFile.ID3v2Tag()) {
      setId3v2Popm(wavFile.ID3v2Tag());
      ok = wavFile.save();
    }
  } else if (ext == ".aiff" || ext == ".aif" || ext == ".aifc") {
    TagLib::RIFF::AIFF::File aiffFile(tlTempPath);
    if (aiffFile.isValid()) {
      if (auto *id3v2 = dynamic_cast<TagLib::ID3v2::Tag *>(aiffFile.tag())) {
        setId3v2Popm(id3v2);
        ok = aiffFile.save();
      }
    }
  } else if (ext == ".flac") {
    TagLib::FLAC::File flacFile(tlTempPath);
    if (flacFile.isValid() && flacFile.xiphComment(true)) {
      auto *xiph = flacFile.xiphComment(true);
      xiph->removeFields("RATING");
      if (rating > 0) {
        xiph->addField("RATING", std::to_string(rating * 20));
      }
      ok = flacFile.save();
    }
  } else if (ext == ".ogg" || ext == ".oga") {
    TagLib::Ogg::Vorbis::File oggFile(tlTempPath);
    if (oggFile.isValid() && oggFile.tag()) {
      auto *xiph = oggFile.tag();
      xiph->removeFields("RATING");
      if (rating > 0) {
        xiph->addField("RATING", std::to_string(rating * 20));
      }
      ok = oggFile.save();
    }
  } else if (ext == ".opus") {
    TagLib::Ogg::Opus::File opusFile(tlTempPath);
    if (opusFile.isValid() && opusFile.tag()) {
      auto *xiph = opusFile.tag();
      xiph->removeFields("RATING");
      if (rating > 0) {
        xiph->addField("RATING", std::to_string(rating * 20));
      }
      ok = opusFile.save();
    }
  } else {
    TagLib::FileRef f(tlTempPath);
    if (!f.isNull() && f.file() && f.file()->isValid()) {
      auto props = f.file()->properties();
      if (rating > 0) {
        props.replace("RATING", TagLib::StringList(std::to_string(rating)));
      } else {
        props.erase("RATING");
      }
      f.file()->setProperties(props);
      ok = f.file()->save();
    }
  }

  if (!ok) {
    std::error_code rmEc;
    fs::remove(tmpFsPath, rmEc);
    if (outError)
      *outError = "Failed to save rating for format '" + ext + "'.";
    return false;
  }

  return finalizeAtomicEdit(tmpFsPath, srcPath, outError);
}

bool TagLibMetadataAdapter::writeCoverArt(const std::string &filePath,
                                          const std::vector<uint8_t> &imageData,
                                          const std::string &mimeType,
                                          std::string *outError) {
  if (imageData.empty()) {
    if (outError)
      *outError = "Image data is empty.";
    return false;
  }

  const std::string cleanPath = stripCueSuffix(filePath);
  const fs::path srcPath = pathFromUtf8(cleanPath);
  std::string tempPath;
  fs::path tmpFsPath;
  if (!copyForAtomicEdit(srcPath, cleanPath, tempPath, tmpFsPath, outError)) {
    return false;
  }

  // Always trust actual binary header over caller-supplied MIME
  const std::string realMime =
      detectMimeType(imageData.data(), imageData.size());
  (void)mimeType;

  bool ok = false;
  bool formatSupported = true;
  const std::string ext = getFileExtension(cleanPath);
  const TagLib::FileName tlTempPath = toTagLibFileName(tempPath);

  if (ext == ".mp3" || ext == ".mp2" || ext == ".mp1" || ext == ".mpa") {
    TagLib::MPEG::File mpegFile(tlTempPath);
    if (mpegFile.isValid() && mpegFile.ID3v2Tag(true)) {
      setId3v2Picture(mpegFile.ID3v2Tag(true), imageData, realMime);
      ok = mpegFile.save();
    }
  } else if (ext == ".wav") {
    TagLib::RIFF::WAV::File wavFile(tlTempPath);
    if (wavFile.isValid() && wavFile.ID3v2Tag()) {
      setId3v2Picture(wavFile.ID3v2Tag(), imageData, realMime);
      ok = wavFile.save();
    }
  } else if (ext == ".aiff" || ext == ".aif" || ext == ".aifc") {
    TagLib::RIFF::AIFF::File aiffFile(tlTempPath);
    if (aiffFile.isValid()) {
      if (auto *id3v2 = dynamic_cast<TagLib::ID3v2::Tag *>(aiffFile.tag())) {
        setId3v2Picture(id3v2, imageData, realMime);
        ok = aiffFile.save();
      }
    }
  } else if (ext == ".flac") {
    TagLib::FLAC::File flacFile(tlTempPath);
    if (flacFile.isValid()) {
      flacFile.removePictures();
      if (flacFile.xiphComment()) {
        flacFile.xiphComment()->removeAllPictures();
        clearRawXiphPictureFields(flacFile.xiphComment());
      }
      if (flacFile.ID3v2Tag()) {
        clearId3v2Pictures(flacFile.ID3v2Tag());
      }
      auto *pic = new TagLib::FLAC::Picture();
      pic->setData(TagLib::ByteVector(
          reinterpret_cast<const char *>(imageData.data()), imageData.size()));
      pic->setType(TagLib::FLAC::Picture::FrontCover);
      pic->setMimeType(TagLib::String(realMime, TagLib::String::UTF8));
      flacFile.addPicture(pic);
      ok = flacFile.save();
    }
  } else if (ext == ".ogg" || ext == ".oga") {
    TagLib::Ogg::Vorbis::File vorbisFile(tlTempPath);
    if (vorbisFile.isValid() && vorbisFile.tag()) {
      setXiphPicture(vorbisFile.tag(), imageData, realMime);
      ok = vorbisFile.save();
    }
#if defined(PIC_AUDIO_HAS_TAGLIB_OGGFLAC)
    if (!ok) {
      TagLib::Ogg::FLAC::File oggFlacFile(tlTempPath);
      if (oggFlacFile.isValid() && oggFlacFile.tag()) {
        setXiphPicture(oggFlacFile.tag(), imageData, realMime);
        ok = oggFlacFile.save();
      }
    }
#endif
    if (!ok) {
      TagLib::Ogg::Opus::File opusFile(tlTempPath);
      if (opusFile.isValid() && opusFile.tag()) {
        setXiphPicture(opusFile.tag(), imageData, realMime);
        ok = opusFile.save();
      }
    }
  } else if (ext == ".opus" || ext == ".spx") {
    TagLib::Ogg::Opus::File opusFile(tlTempPath);
    if (opusFile.isValid() && opusFile.tag()) {
      setXiphPicture(opusFile.tag(), imageData, realMime);
      ok = opusFile.save();
    }
#if defined(PIC_AUDIO_HAS_TAGLIB_SPEEX)
    if (!ok) {
      TagLib::Ogg::Speex::File speexFile(tlTempPath);
      if (speexFile.isValid() && speexFile.tag()) {
        setXiphPicture(speexFile.tag(), imageData, realMime);
        ok = speexFile.save();
      }
    }
#endif
  } else if (ext == ".m4a" || ext == ".mp4" || ext == ".alac" ||
             ext == ".m4b" || ext == ".m4r") {
    TagLib::MP4::File mp4File(tlTempPath);
    if (mp4File.isValid() && mp4File.tag()) {
      TagLib::MP4::CoverArt::Format fmt = TagLib::MP4::CoverArt::JPEG;
      if (realMime == "image/png") {
        fmt = TagLib::MP4::CoverArt::PNG;
      } else if (realMime == "image/gif") {
        fmt = TagLib::MP4::CoverArt::GIF;
      } else if (realMime == "image/bmp") {
        fmt = TagLib::MP4::CoverArt::BMP;
      } else if (realMime != "image/jpeg") {
        if (outError) {
          *outError =
              "MP4/M4A containers require JPEG, PNG, GIF, or BMP artwork.";
        }
        std::error_code rmEc;
        fs::remove(tmpFsPath, rmEc);
        return false;
      }
      TagLib::MP4::CoverArt art(
          fmt,
          TagLib::ByteVector(reinterpret_cast<const char *>(imageData.data()),
                             imageData.size()));
      TagLib::MP4::CoverArtList list;
      list.append(art);
      mp4File.tag()->setItem("covr", TagLib::MP4::Item(list));
      ok = mp4File.save();
    }
  } else if (ext == ".dsf") {
#if defined(PIC_AUDIO_HAS_TAGLIB_DSF)
    TagLib::DSF::File dsfFile(tlTempPath);
    if (dsfFile.isValid()) {
      if (auto *id3v2 = dynamic_cast<TagLib::ID3v2::Tag *>(dsfFile.tag())) {
        setId3v2Picture(id3v2, imageData, realMime);
        ok = dsfFile.save();
      }
    }
#else
    formatSupported = false;
#endif
  } else if (ext == ".dff") {
#if defined(PIC_AUDIO_HAS_TAGLIB_DSDIFF)
    TagLib::DSDIFF::File dffFile(tlTempPath);
    if (dffFile.isValid() && dffFile.ID3v2Tag(true)) {
      setId3v2Picture(dffFile.ID3v2Tag(true), imageData, realMime);
      ok = dffFile.save();
    }
#else
    formatSupported = false;
#endif
  } else if (ext == ".ape") {
    TagLib::APE::File apeFile(tlTempPath);
    if (apeFile.isValid() && apeFile.APETag(true)) {
      setApePicture(apeFile.APETag(true), imageData, realMime);
      ok = apeFile.save();
    }
  } else if (ext == ".wv") {
    TagLib::WavPack::File wvFile(tlTempPath);
    if (wvFile.isValid() && wvFile.APETag(true)) {
      setApePicture(wvFile.APETag(true), imageData, realMime);
      ok = wvFile.save();
    }
  } else if (ext == ".mpc" || ext == ".mp+" || ext == ".mpp") {
#if defined(PIC_AUDIO_HAS_TAGLIB_MPC)
    TagLib::MPC::File mpcFile(tlTempPath);
    if (mpcFile.isValid() && mpcFile.APETag(true)) {
      setApePicture(mpcFile.APETag(true), imageData, realMime);
      ok = mpcFile.save();
    }
#else
    formatSupported = false;
#endif
  } else if (ext == ".tta") {
#if defined(PIC_AUDIO_HAS_TAGLIB_TRUEAUDIO)
    TagLib::TrueAudio::File ttaFile(tlTempPath);
    if (ttaFile.isValid() && ttaFile.ID3v2Tag(true)) {
      setId3v2Picture(ttaFile.ID3v2Tag(true), imageData, realMime);
      ok = ttaFile.save();
    }
#else
    formatSupported = false;
#endif
  } else if (ext == ".wma" || ext == ".asf") {
    TagLib::ASF::File asfFile(tlTempPath);
    if (asfFile.isValid() && asfFile.tag()) {
      TagLib::ASF::Picture pic;
      pic.setType(TagLib::ASF::Picture::FrontCover);
      pic.setMimeType(TagLib::String(realMime, TagLib::String::UTF8));
      pic.setDescription("");
      pic.setPicture(TagLib::ByteVector(
          reinterpret_cast<const char *>(imageData.data()), imageData.size()));
      asfFile.tag()->removeItem("WM/Picture");
      asfFile.tag()->setAttribute("WM/Picture", TagLib::ASF::Attribute(pic));
      ok = asfFile.save();
    }
  } else {
    formatSupported = false;
  }

  if (!ok) {
    std::error_code rmEc;
    fs::remove(tmpFsPath, rmEc);
    if (outError) {
      *outError = formatSupported
                      ? ("Failed to embed artwork into '" + ext + "' file.")
                      : ("Embedding artwork is not supported for format '" +
                         ext + "'.");
    }
    return false;
  }

  if (finalizeAtomicEdit(tmpFsPath, srcPath, outError)) {
    invalidateFolderCacheForFile(cleanPath);
    return true;
  }
  return false;
}

bool TagLibMetadataAdapter::removeCoverArt(const std::string &filePath,
                                           std::string *outError) {
  const std::string cleanPath = stripCueSuffix(filePath);
  const fs::path srcPath = pathFromUtf8(cleanPath);
  std::string tempPath;
  fs::path tmpFsPath;
  if (!copyForAtomicEdit(srcPath, cleanPath, tempPath, tmpFsPath, outError)) {
    return false;
  }

  bool ok = false;
  bool formatSupported = true;
  const std::string ext = getFileExtension(cleanPath);
  const TagLib::FileName tlTempPath = toTagLibFileName(tempPath);

  if (ext == ".mp3" || ext == ".mp2" || ext == ".mp1" || ext == ".mpa") {
    TagLib::MPEG::File mpegFile(tlTempPath);
    if (mpegFile.isValid()) {
      if (mpegFile.ID3v2Tag()) {
        clearId3v2Pictures(mpegFile.ID3v2Tag());
        ok = mpegFile.save();
      } else {
        ok = true;
      }
    }
  } else if (ext == ".wav") {
    TagLib::RIFF::WAV::File wavFile(tlTempPath);
    if (wavFile.isValid()) {
      if (wavFile.hasID3v2Tag()) {
        clearId3v2Pictures(wavFile.ID3v2Tag());
        ok = wavFile.save();
      } else {
        ok = true;
      }
    }
  } else if (ext == ".aiff" || ext == ".aif" || ext == ".aifc") {
    TagLib::RIFF::AIFF::File aiffFile(tlTempPath);
    if (aiffFile.isValid()) {
      if (aiffFile.hasID3v2Tag()) {
        clearId3v2Pictures(
            dynamic_cast<TagLib::ID3v2::Tag *>(aiffFile.tag()));
        ok = aiffFile.save();
      } else {
        ok = true;
      }
    }
  } else if (ext == ".flac") {
    TagLib::FLAC::File flacFile(tlTempPath);
    if (flacFile.isValid()) {
      flacFile.removePictures();
      if (flacFile.xiphComment()) {
        flacFile.xiphComment()->removeAllPictures();
        clearRawXiphPictureFields(flacFile.xiphComment());
      }
      if (flacFile.ID3v2Tag()) {
        clearId3v2Pictures(flacFile.ID3v2Tag());
      }
      ok = flacFile.save();
    }
  } else if (ext == ".ogg" || ext == ".oga") {
    TagLib::Ogg::Vorbis::File vorbisFile(tlTempPath);
    if (vorbisFile.isValid() && vorbisFile.tag()) {
      vorbisFile.tag()->removeAllPictures();
      clearRawXiphPictureFields(vorbisFile.tag());
      ok = vorbisFile.save();
    }
#if defined(PIC_AUDIO_HAS_TAGLIB_OGGFLAC)
    if (!ok) {
      TagLib::Ogg::FLAC::File oggFlacFile(tlTempPath);
      if (oggFlacFile.isValid() && oggFlacFile.tag()) {
        oggFlacFile.tag()->removeAllPictures();
        clearRawXiphPictureFields(oggFlacFile.tag());
        ok = oggFlacFile.save();
      }
    }
#endif
    if (!ok) {
      TagLib::Ogg::Opus::File opusFile(tlTempPath);
      if (opusFile.isValid() && opusFile.tag()) {
        opusFile.tag()->removeAllPictures();
        clearRawXiphPictureFields(opusFile.tag());
        ok = opusFile.save();
      }
    }
  } else if (ext == ".opus" || ext == ".spx") {
    TagLib::Ogg::Opus::File opusFile(tlTempPath);
    if (opusFile.isValid() && opusFile.tag()) {
      opusFile.tag()->removeAllPictures();
      clearRawXiphPictureFields(opusFile.tag());
      ok = opusFile.save();
    }
#if defined(PIC_AUDIO_HAS_TAGLIB_SPEEX)
    if (!ok) {
      TagLib::Ogg::Speex::File speexFile(tlTempPath);
      if (speexFile.isValid() && speexFile.tag()) {
        speexFile.tag()->removeAllPictures();
        clearRawXiphPictureFields(speexFile.tag());
        ok = speexFile.save();
      }
    }
#endif
  } else if (ext == ".m4a" || ext == ".mp4" || ext == ".alac" ||
             ext == ".m4b" || ext == ".m4r") {
    TagLib::MP4::File mp4File(tlTempPath);
    if (mp4File.isValid() && mp4File.tag()) {
      mp4File.tag()->removeItem("covr");
      ok = mp4File.save();
    }
  } else if (ext == ".dsf") {
#if defined(PIC_AUDIO_HAS_TAGLIB_DSF)
    TagLib::DSF::File dsfFile(tlTempPath);
    if (dsfFile.isValid()) {
      if (auto *id3v2 = dynamic_cast<TagLib::ID3v2::Tag *>(dsfFile.tag())) {
        clearId3v2Pictures(id3v2);
        ok = dsfFile.save();
      } else {
        ok = true;
      }
    }
#else
    formatSupported = false;
#endif
  } else if (ext == ".dff") {
#if defined(PIC_AUDIO_HAS_TAGLIB_DSDIFF)
    TagLib::DSDIFF::File dffFile(tlTempPath);
    if (dffFile.isValid()) {
      if (dffFile.hasID3v2Tag()) {
        clearId3v2Pictures(dffFile.ID3v2Tag(false));
        ok = dffFile.save();
      } else {
        ok = true;
      }
    }
#else
    formatSupported = false;
#endif
  } else if (ext == ".ape") {
    TagLib::APE::File apeFile(tlTempPath);
    if (apeFile.isValid()) {
      if (apeFile.APETag()) {
        apeFile.APETag()->removeItem("Cover Art (Front)");
        apeFile.APETag()->removeItem("Cover Art");
        ok = apeFile.save();
      } else {
        ok = true;
      }
    }
  } else if (ext == ".wv") {
    TagLib::WavPack::File wvFile(tlTempPath);
    if (wvFile.isValid()) {
      if (wvFile.APETag()) {
        wvFile.APETag()->removeItem("Cover Art (Front)");
        wvFile.APETag()->removeItem("Cover Art");
        ok = wvFile.save();
      } else {
        ok = true;
      }
    }
  } else if (ext == ".mpc" || ext == ".mp+" || ext == ".mpp") {
#if defined(PIC_AUDIO_HAS_TAGLIB_MPC)
    TagLib::MPC::File mpcFile(tlTempPath);
    if (mpcFile.isValid()) {
      if (mpcFile.APETag()) {
        mpcFile.APETag()->removeItem("Cover Art (Front)");
        mpcFile.APETag()->removeItem("Cover Art");
        ok = mpcFile.save();
      } else {
        ok = true;
      }
    }
#else
    formatSupported = false;
#endif
  } else if (ext == ".tta") {
#if defined(PIC_AUDIO_HAS_TAGLIB_TRUEAUDIO)
    TagLib::TrueAudio::File ttaFile(tlTempPath);
    if (ttaFile.isValid()) {
      if (ttaFile.ID3v2Tag()) {
        clearId3v2Pictures(ttaFile.ID3v2Tag());
        ok = ttaFile.save();
      } else {
        ok = true;
      }
    }
#else
    formatSupported = false;
#endif
  } else if (ext == ".wma" || ext == ".asf") {
    TagLib::ASF::File asfFile(tlTempPath);
    if (asfFile.isValid() && asfFile.tag()) {
      asfFile.tag()->removeItem("WM/Picture");
      ok = asfFile.save();
    }
  } else {
    formatSupported = false;
  }

  if (!ok) {
    std::error_code rmEc;
    fs::remove(tmpFsPath, rmEc);
    if (outError) {
      *outError = formatSupported
                      ? ("Failed to remove artwork from '" + ext + "' file.")
                      : ("Removing artwork is not supported for format '" +
                         ext + "'.");
    }
    return false;
  }

  if (finalizeAtomicEdit(tmpFsPath, srcPath, outError)) {
    invalidateFolderCacheForFile(cleanPath);
    return true;
  }
  return false;
}

} // namespace adapters
