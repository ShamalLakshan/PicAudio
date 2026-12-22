#include "adapters/audio/CueSheetParser.hpp"
#include "adapters/metadata/TagLibMetadataAdapter.hpp"
#include "adapters/storage/SqliteDatabaseAdapter.hpp"
#include "adapters/ui_qt/models/TrackListModel.hpp"
#include "adapters/ui_qt/providers/AlbumArtImageProvider.hpp"
#include "adapters/ui_qt/providers/ArtistArtImageProvider.hpp"
#include "adapters/ui_qt/providers/ArtistImageManager.hpp"
#include "adapters/ui_qt/providers/CoverArtArchiveService.hpp"
#include "adapters/ui_qt/providers/DeezerArtistImageService.hpp"
#include "core/services/PlayerService.hpp"
#include "mocks/MockAudioEnginePort.hpp"
#include <QBuffer>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QImage>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

namespace fs = std::filesystem;

static void ensureMetadataTestGuiApp() {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  if (!QCoreApplication::instance()) {
    static int argc = 1;
    static char appName[] = "picaudio_tests";
    static char *argv[] = {appName, nullptr};
    new QGuiApplication(argc, argv);
  }
}

class MetadataArtTest : public ::testing::Test {
protected:
  fs::path m_testDir;

  void SetUp() override {
    ensureMetadataTestGuiApp();
    m_testDir = fs::temp_directory_path() / "picaudio_test_art";
    fs::remove_all(m_testDir);
    fs::create_directories(m_testDir);
  }

  void TearDown() override { fs::remove_all(m_testDir); }

  void writeDummyFile(const fs::path &path, const std::vector<uint8_t> &data) {
    fs::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary);
    ofs.write(reinterpret_cast<const char *>(data.data()), data.size());
  }

  static std::vector<uint8_t> createValidImageBytes() {
    QImage img(4, 4, QImage::Format_RGB32);
    img.fill(Qt::red);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    img.save(&buffer, "PNG");
    return std::vector<uint8_t>(bytes.begin(), bytes.end());
  }
};

TEST_F(MetadataArtTest, DetectsCommonMimeTypesFromMagicBytes) {
  std::vector<uint8_t> jpegHeader = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10};
  EXPECT_EQ(adapters::TagLibMetadataAdapter::detectMimeType(jpegHeader.data(),
                                                            jpegHeader.size()),
            "image/jpeg");

  std::vector<uint8_t> pngHeader = {0x89, 0x50, 0x4E, 0x47,
                                    0x0D, 0x0A, 0x1A, 0x0A};
  EXPECT_EQ(adapters::TagLibMetadataAdapter::detectMimeType(pngHeader.data(),
                                                            pngHeader.size()),
            "image/png");

  std::vector<uint8_t> webpHeader = {'R', 'I', 'F', 'F', 0,   0,
                                     0,   0,   'W', 'E', 'B', 'P'};
  EXPECT_EQ(adapters::TagLibMetadataAdapter::detectMimeType(webpHeader.data(),
                                                            webpHeader.size()),
            "image/webp");

  std::vector<uint8_t> gifHeader = {'G', 'I', 'F', '8', '9', 'a'};
  EXPECT_EQ(adapters::TagLibMetadataAdapter::detectMimeType(gifHeader.data(),
                                                            gifHeader.size()),
            "image/gif");

  std::vector<uint8_t> bmpHeader = {'B', 'M', 0, 0};
  EXPECT_EQ(adapters::TagLibMetadataAdapter::detectMimeType(bmpHeader.data(),
                                                            bmpHeader.size()),
            "image/bmp");
}

TEST_F(MetadataArtTest, SupportsAllCommonAudioExtensionsCaseInsensitively) {
  adapters::TagLibMetadataAdapter adapter;
  EXPECT_TRUE(adapter.supportsFormat(".flac"));
  EXPECT_TRUE(adapter.supportsFormat(".FLAC"));
  EXPECT_TRUE(adapter.supportsFormat(".mp3"));
  EXPECT_TRUE(adapter.supportsFormat(".MP3"));
  EXPECT_TRUE(adapter.supportsFormat(".mp2"));
  EXPECT_TRUE(adapter.supportsFormat(".mp1"));
  EXPECT_TRUE(adapter.supportsFormat(".m4a"));
  EXPECT_TRUE(adapter.supportsFormat(".M4A"));
  EXPECT_TRUE(adapter.supportsFormat(".m4b"));
  EXPECT_TRUE(adapter.supportsFormat(".m4r"));
  EXPECT_TRUE(adapter.supportsFormat(".alac"));
  EXPECT_TRUE(adapter.supportsFormat(".aac"));
  EXPECT_TRUE(adapter.supportsFormat(".adts"));
  EXPECT_TRUE(adapter.supportsFormat(".wav"));
  EXPECT_TRUE(adapter.supportsFormat(".w64"));
  EXPECT_TRUE(adapter.supportsFormat(".aiff"));
  EXPECT_TRUE(adapter.supportsFormat(".aif"));
  EXPECT_TRUE(adapter.supportsFormat(".aifc"));
  EXPECT_TRUE(adapter.supportsFormat(".caf"));
  EXPECT_TRUE(adapter.supportsFormat(".au"));
  EXPECT_TRUE(adapter.supportsFormat(".snd"));
  EXPECT_TRUE(adapter.supportsFormat(".ogg"));
  EXPECT_TRUE(adapter.supportsFormat(".oga"));
  EXPECT_TRUE(adapter.supportsFormat(".opus"));
  EXPECT_TRUE(adapter.supportsFormat(".spx"));
  EXPECT_TRUE(adapter.supportsFormat(".dsf"));
  EXPECT_TRUE(adapter.supportsFormat(".dff"));
  EXPECT_TRUE(adapter.supportsFormat(".wsd"));
  EXPECT_TRUE(adapter.supportsFormat(".ape"));
  EXPECT_TRUE(adapter.supportsFormat(".wv"));
  EXPECT_TRUE(adapter.supportsFormat(".tak"));
  EXPECT_TRUE(adapter.supportsFormat(".tta"));
  EXPECT_TRUE(adapter.supportsFormat(".shn"));
  EXPECT_TRUE(adapter.supportsFormat(".mpc"));
  EXPECT_TRUE(adapter.supportsFormat(".wma"));
  EXPECT_TRUE(adapter.supportsFormat(".asf"));
  EXPECT_TRUE(adapter.supportsFormat(".mka"));
  EXPECT_TRUE(adapter.supportsFormat(".weba"));
  EXPECT_TRUE(adapter.supportsFormat(".webm"));
  EXPECT_TRUE(adapter.supportsFormat(".ac3"));
  EXPECT_TRUE(adapter.supportsFormat(".eac3"));
  EXPECT_TRUE(adapter.supportsFormat(".dts"));
  EXPECT_TRUE(adapter.supportsFormat(".mlp"));
  EXPECT_TRUE(adapter.supportsFormat(".thd"));
  EXPECT_FALSE(adapter.supportsFormat(".txt"));
  EXPECT_FALSE(adapter.supportsFormat(".pdf"));
  EXPECT_FALSE(adapter.supportsFormat(".jpg"));
  EXPECT_FALSE(adapter.supportsFormat(".mkv"));
  EXPECT_FALSE(adapter.supportsFormat(".avi"));
}

TEST_F(MetadataArtTest, AllowedFilterGroupsRestrictsSupportsFormat) {
  adapters::TagLibMetadataAdapter adapter;
  adapter.setAllowedFilterGroups({"FLAC", "OPUS"});
  EXPECT_TRUE(adapter.supportsFormat(".flac"));
  EXPECT_TRUE(adapter.supportsFormat(".opus"));
  EXPECT_TRUE(adapter.supportsFormat(".cue"));
  EXPECT_FALSE(adapter.supportsFormat(".mp3"));
  EXPECT_FALSE(adapter.supportsFormat(".wav"));

  adapter.setAllowedFilterGroups({});
  EXPECT_TRUE(adapter.supportsFormat(".mp3"));
  EXPECT_TRUE(adapter.supportsFormat(".wav"));
}

TEST_F(MetadataArtTest, ExtractRejectsZeroByteAndCorruptFiles) {
  adapters::TagLibMetadataAdapter adapter;
  fs::path emptyFlac = m_testDir / "empty.flac";
  fs::path corruptMp3 = m_testDir / "corrupt.mp3";
  fs::path corruptDsf = m_testDir / "corrupt.dsf";

  writeDummyFile(emptyFlac, {});
  writeDummyFile(corruptMp3, {'N', 'O', 'T', '_', 'A', 'U', 'D', 'I', 'O'});
  writeDummyFile(corruptDsf, {'D', 'S', 'D', ' ', 0, 0, 0, 0});

  EXPECT_FALSE(adapter.extract(emptyFlac.string()).has_value());
  EXPECT_FALSE(adapter.extract(corruptMp3.string()).has_value());
  EXPECT_FALSE(adapter.extract(corruptDsf.string()).has_value());
}

TEST_F(MetadataArtTest, AlbumIsLosslessCodecCoversAllLosslessFormats) {
  EXPECT_TRUE(core::Album::isLosslessCodec("FLAC"));
  EXPECT_TRUE(core::Album::isLosslessCodec("WAV"));
  EXPECT_TRUE(core::Album::isLosslessCodec("ALAC"));
  EXPECT_TRUE(core::Album::isLosslessCodec("AIFF"));
  EXPECT_TRUE(core::Album::isLosslessCodec("APE"));
  EXPECT_TRUE(core::Album::isLosslessCodec("WAVPACK"));
  EXPECT_TRUE(core::Album::isLosslessCodec("TAK"));
  EXPECT_TRUE(core::Album::isLosslessCodec("TTA"));
  EXPECT_TRUE(core::Album::isLosslessCodec("SHN"));
  EXPECT_TRUE(core::Album::isLosslessCodec("WMA LOSSLESS"));
  EXPECT_TRUE(core::Album::isLosslessCodec("MLP"));
  EXPECT_TRUE(core::Album::isLosslessCodec("TRUEHD"));
  EXPECT_FALSE(core::Album::isLosslessCodec("MP3"));
  EXPECT_FALSE(core::Album::isLosslessCodec("OPUS"));
  EXPECT_FALSE(core::Album::isLosslessCodec("AAC"));
}

TEST_F(MetadataArtTest, DiscoversMixedCaseFolderArtwork) {
  adapters::TagLibMetadataAdapter adapter;
  fs::path albumDir = m_testDir / "Pink Floyd - Dark Side";
  fs::path dummyTrack = albumDir / "01 - Speak to Me.flac";
  fs::path coverFile = albumDir / "Cover.JPG";

  std::vector<uint8_t> jpegData = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10,
                                   'J',  'F',  'I',  'F',  0x00};
  writeDummyFile(dummyTrack, {0x66, 0x4C, 0x61, 0x43}); // "fLaC" dummy
  writeDummyFile(coverFile, jpegData);

  auto artOpt = adapter.extractArtwork(dummyTrack.string());
  ASSERT_TRUE(artOpt.has_value());
  EXPECT_EQ(artOpt->mimeType, "image/jpeg");
  EXPECT_FALSE(artOpt->artHash.empty());
  EXPECT_EQ(artOpt->data, jpegData);
}

TEST_F(MetadataArtTest, DiscoversArtworkFromParentOfDiscSubdirectory) {
  adapters::TagLibMetadataAdapter adapter;
  fs::path albumRoot = m_testDir / "The Wall";
  fs::path cd1Dir = albumRoot / "CD1";
  fs::path trackInCd1 = cd1Dir / "01 - In The Flesh.flac";
  fs::path rootCover = albumRoot / "folder.png";

  std::vector<uint8_t> pngData = {0x89, 0x50, 0x4E, 0x47, 0x0D,
                                  0x0A, 0x1A, 0x0A, 0x00};
  writeDummyFile(trackInCd1, {0x66, 0x4C, 0x61, 0x43});
  writeDummyFile(rootCover, pngData);

  auto artOpt = adapter.extractArtwork(trackInCd1.string());
  ASSERT_TRUE(artOpt.has_value());
  EXPECT_EQ(artOpt->mimeType, "image/png");
  EXPECT_EQ(artOpt->data, pngData);
}

TEST_F(MetadataArtTest, DatabaseResolvesTrackArtistWhenAlbumArtistMissing) {
  adapters::SqliteDatabaseAdapter db;
  std::string dbPath = (m_testDir / "test_music.db").string();
  ASSERT_TRUE(db.initialize(dbPath));

  core::Track t1;
  t1.id = "trk_1";
  t1.filePath = "/music/Radiohead/Kid A/01.flac";
  t1.title = "Everything in Its Right Place";
  t1.artist = "Radiohead";
  t1.album = "Kid A";
  t1.albumArtist = ""; // Missing album artist tag
  t1.genre = "Electronic";
  t1.year = 2000;
  t1.trackNumber = 1;
  t1.durationMs = 250000;
  t1.codec = "FLAC";

  ASSERT_TRUE(db.saveTrack(t1));

  auto albums = db.getAllAlbums();
  ASSERT_EQ(albums.size(), 1u);
  EXPECT_EQ(albums[0].title, "Kid A");
  EXPECT_EQ(albums[0].artist, "Radiohead");
}

TEST_F(MetadataArtTest, DatabaseResolvesLegacyUnknownArtistToTrackArtist) {
  adapters::SqliteDatabaseAdapter db;
  std::string dbPath = (m_testDir / "test_legacy.db").string();
  ASSERT_TRUE(db.initialize(dbPath));

  core::Track t1;
  t1.id = "trk_legacy";
  t1.filePath = "/music/Daft Punk/Discovery/01.flac";
  t1.title = "One More Time";
  t1.artist = "Daft Punk";
  t1.album = "Discovery";
  t1.albumArtist = "Unknown Artist"; // Legacy default before fix
  t1.durationMs = 320000;
  t1.codec = "FLAC";

  ASSERT_TRUE(db.saveTrack(t1));

  auto albums = db.getAllAlbums();
  ASSERT_EQ(albums.size(), 1u);
  EXPECT_EQ(albums[0].title, "Discovery");
  EXPECT_EQ(albums[0].artist, "Daft Punk");
}

TEST_F(MetadataArtTest, DatabaseResolvesCompilationWithAlbumArtist) {
  adapters::SqliteDatabaseAdapter db;
  std::string dbPath = (m_testDir / "test_comp.db").string();
  ASSERT_TRUE(db.initialize(dbPath));

  core::Track t1;
  t1.id = "trk_c1";
  t1.filePath = "/music/Comp/01.flac";
  t1.title = "Song A";
  t1.artist = "Artist One";
  t1.album = "Summer Hits";
  t1.albumArtist = "Various Artists";
  t1.durationMs = 180000;

  core::Track t2;
  t2.id = "trk_c2";
  t2.filePath = "/music/Comp/02.flac";
  t2.title = "Song B";
  t2.artist = "Artist Two";
  t2.album = "Summer Hits";
  t2.albumArtist = "Various Artists";
  t2.durationMs = 200000;

  ASSERT_TRUE(db.saveTrack(t1));
  ASSERT_TRUE(db.saveTrack(t2));

  auto albums = db.getAllAlbums();
  ASSERT_EQ(albums.size(), 1u);
  EXPECT_EQ(albums[0].title, "Summer Hits");
  EXPECT_EQ(albums[0].artist, "Various Artists");

  // Querying tracks for album by Various Artists returns all compilation tracks
  auto tracks = db.getTracksByAlbum("Summer Hits", "Various Artists");
  EXPECT_EQ(tracks.size(), 2u);
}

TEST_F(MetadataArtTest, TrackListModelResolvesArtistForAlbumArtistRole) {
  TrackListModel model;

  core::Track t1;
  t1.id = "t1";
  t1.title = "Track 1";
  t1.artist = "The Beatles";
  t1.album = "Abbey Road";
  t1.albumArtist = ""; // Empty

  core::Track t2;
  t2.id = "t2";
  t2.title = "Track 2";
  t2.artist = "The Beatles";
  t2.album = "Abbey Road";
  t2.albumArtist = "Unknown Artist"; // Legacy placeholder

  core::Track t3;
  t3.id = "t3";
  t3.title = "Track 3";
  t3.artist = "Featuring Artist";
  t3.album = "Solo Album";
  t3.albumArtist = "Primary Artist"; // Explicit album artist

  model.setTracks({t1, t2, t3});

  QModelIndex idx1 = model.index(0, 0);
  QModelIndex idx2 = model.index(1, 0);
  QModelIndex idx3 = model.index(2, 0);

  EXPECT_EQ(model.data(idx1, TrackListModel::AlbumArtistRole).toString(),
            "The Beatles");
  EXPECT_EQ(model.data(idx2, TrackListModel::AlbumArtistRole).toString(),
            "The Beatles");
  EXPECT_EQ(model.data(idx3, TrackListModel::AlbumArtistRole).toString(),
            "Primary Artist");
}

TEST_F(MetadataArtTest, AlbumGroupingMergesFeaturingArtistsWhenEnabled) {
  adapters::SqliteDatabaseAdapter db;
  std::string dbPath = (m_testDir / "test_grouping_enabled.db").string();
  ASSERT_TRUE(db.initialize(dbPath));

  core::Track t1;
  t1.id = "trk_dre_1";
  t1.filePath = "/music/2001/01.flac";
  t1.title = "The Watcher";
  t1.artist = "Dr. Dre";
  t1.album = "2001";
  t1.albumArtist = "";
  t1.durationMs = 200000;

  core::Track t2;
  t2.id = "trk_dre_2";
  t2.filePath = "/music/2001/02.flac";
  t2.title = "Still D.R.E.";
  t2.artist = "Dr. Dre feat. Snoop Dogg";
  t2.album = "2001";
  t2.albumArtist = "";
  t2.durationMs = 270000;

  core::Track t3;
  t3.id = "trk_dre_3";
  t3.filePath = "/music/2001/03.flac";
  t3.title = "Forgot About Dre";
  t3.artist = "Dr. Dre feat. Eminem";
  t3.album = "2001";
  t3.albumArtist = "";
  t3.durationMs = 220000;

  ASSERT_TRUE(db.saveTrack(t1));
  ASSERT_TRUE(db.saveTrack(t2));
  ASSERT_TRUE(db.saveTrack(t3));

  db.setGroupAlbumsByTitle(true);
  EXPECT_TRUE(db.groupAlbumsByTitle());

  auto albums = db.getAllAlbums();
  ASSERT_EQ(albums.size(), 1u);
  EXPECT_EQ(albums[0].title, "2001");
  EXPECT_EQ(albums[0].artist, "Dr. Dre");
  EXPECT_EQ(albums[0].trackCount, 3u);
  EXPECT_EQ(db.getAlbumCount(), 1u);

  auto tracks = db.getTracksByAlbum("2001", "Dr. Dre");
  EXPECT_EQ(tracks.size(), 3u);
}

TEST_F(MetadataArtTest, AlbumGroupingSplitsFeaturingArtistsWhenDisabled) {
  adapters::SqliteDatabaseAdapter db;
  std::string dbPath = (m_testDir / "test_grouping_disabled.db").string();
  ASSERT_TRUE(db.initialize(dbPath));

  core::Track t1;
  t1.id = "trk_dre_1";
  t1.filePath = "/music/2001/01.flac";
  t1.title = "The Watcher";
  t1.artist = "Dr. Dre";
  t1.album = "2001";
  t1.albumArtist = "";
  t1.durationMs = 200000;

  core::Track t2;
  t2.id = "trk_dre_2";
  t2.filePath = "/music/2001/02.flac";
  t2.title = "Still D.R.E.";
  t2.artist = "Dr. Dre feat. Snoop Dogg";
  t2.album = "2001";
  t2.albumArtist = "";
  t2.durationMs = 270000;

  core::Track t3;
  t3.id = "trk_dre_3";
  t3.filePath = "/music/2001/03.flac";
  t3.title = "Forgot About Dre";
  t3.artist = "Dr. Dre feat. Eminem";
  t3.album = "2001";
  t3.albumArtist = "";
  t3.durationMs = 220000;

  ASSERT_TRUE(db.saveTrack(t1));
  ASSERT_TRUE(db.saveTrack(t2));
  ASSERT_TRUE(db.saveTrack(t3));

  db.setGroupAlbumsByTitle(false);
  EXPECT_FALSE(db.groupAlbumsByTitle());

  auto albums = db.getAllAlbums();
  ASSERT_EQ(albums.size(), 3u);
  EXPECT_EQ(db.getAlbumCount(), 3u);

  auto tracksSolo = db.getTracksByAlbum("2001", "Dr. Dre");
  EXPECT_EQ(tracksSolo.size(), 1u);
  EXPECT_EQ(tracksSolo[0].title, "The Watcher");

  auto tracksSnoop = db.getTracksByAlbum("2001", "Dr. Dre feat. Snoop Dogg");
  EXPECT_EQ(tracksSnoop.size(), 1u);
  EXPECT_EQ(tracksSnoop[0].title, "Still D.R.E.");
}

TEST_F(MetadataArtTest, ArtworkPriorityHonorsPreference) {
  adapters::TagLibMetadataAdapter adapter;
  fs::path albumDir = m_testDir / "PriorityAlbum";
  fs::path dummyTrack = albumDir / "01.flac";
  fs::path coverFile = albumDir / "cover.jpg";

  std::vector<uint8_t> jpegData = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10,
                                   'J',  'F',  'I',  'F',  0x00};
  writeDummyFile(dummyTrack, {0x66, 0x4C, 0x61, 0x43}); // dummy file
  writeDummyFile(coverFile, jpegData);

  // External Folder Art First
  adapter.setArtworkPriority(false);
  auto artFolder = adapter.extractArtwork(dummyTrack.string());
  ASSERT_TRUE(artFolder.has_value());
  EXPECT_EQ(artFolder->data, jpegData);

  // Embedded Tags First (falls back to folder art when embedded missing)
  adapter.setArtworkPriority(true);
  auto artEmbeddedFallback = adapter.extractArtwork(dummyTrack.string());
  ASSERT_TRUE(artEmbeddedFallback.has_value());
  EXPECT_EQ(artEmbeddedFallback->data, jpegData);
}

TEST_F(MetadataArtTest, ImageProviderCachesBothAlbumIdAndArtHash) {
  adapters::SqliteDatabaseAdapter db;
  std::string dbPath = (m_testDir / "test_provider.db").string();
  ASSERT_TRUE(db.initialize(dbPath));

  fs::path albumDir = m_testDir / "AlbumProvider";
  fs::path trackFile = albumDir / "track.flac";
  fs::path coverFile = albumDir / "cover.jpg";
  fs::path cacheDir = m_testDir / "covers_cache";

  std::vector<uint8_t> imgData = createValidImageBytes();
  writeDummyFile(trackFile, {0x66, 0x4C, 0x61, 0x43});
  writeDummyFile(coverFile, imgData);

  adapters::TagLibMetadataAdapter adapter;
  auto artOpt = adapter.extractArtwork(trackFile.string());
  ASSERT_TRUE(artOpt.has_value());
  std::string hash = artOpt->artHash;
  ASSERT_FALSE(hash.empty());

  core::Track t;
  t.id = "trk_provider";
  t.filePath = trackFile.string();
  t.title = "Sample Title";
  t.artist = "Sample Artist";
  t.album = "Sample Album";
  t.albumArtist = "Sample Artist";
  t.artHash = hash;
  ASSERT_TRUE(db.saveTrack(t));

  AlbumArtImageProvider provider(&adapter, &db,
                                 QString::fromStdString(cacheDir.string()));

  // Request using album ID
  QSize sz;
  provider.requestPixmap("alb_Sample Album_Sample Artist", &sz,
                         QSize(200, 200));

  // Cache files use the magic-byte-verified extension (.png for PNG payloads)
  EXPECT_TRUE(fs::exists(cacheDir / "alb_Sample Album_Sample Artist.png"));
  EXPECT_TRUE(fs::exists(cacheDir / (hash + ".png")));
}

TEST_F(MetadataArtTest,
       ImageProviderResolvesLegacyTrackArtistWhenMatchingAlbumId) {
  adapters::SqliteDatabaseAdapter db;
  std::string dbPath = (m_testDir / "test_legacy_match.db").string();
  ASSERT_TRUE(db.initialize(dbPath));

  fs::path albumDir = m_testDir / "LegacyAlbum";
  fs::path trackFile = albumDir / "01.flac";
  fs::path coverFile = albumDir / "cover.jpg";
  fs::path cacheDir = m_testDir / "covers_legacy_cache";

  std::vector<uint8_t> imgData = createValidImageBytes();
  writeDummyFile(trackFile, {0x66, 0x4C, 0x61, 0x43});
  writeDummyFile(coverFile, imgData);

  adapters::TagLibMetadataAdapter adapter;
  auto artOpt = adapter.extractArtwork(trackFile.string());
  ASSERT_TRUE(artOpt.has_value());

  core::Track t;
  t.id = "trk_legacy_match";
  t.filePath = trackFile.string();
  t.title = "Legacy Title";
  t.artist = "Solo Artist";
  t.album = "Legacy Album";
  t.albumArtist = "Unknown Artist"; // Legacy placeholder in database
  t.artHash = artOpt->artHash;
  ASSERT_TRUE(db.saveTrack(t));

  AlbumArtImageProvider provider(&adapter, &db,
                                 QString::fromStdString(cacheDir.string()));

  // Request by effective album card ID (alb_Legacy Album_Solo Artist)
  QSize sz;
  provider.requestPixmap("alb_Legacy Album_Solo Artist", &sz, QSize(200, 200));

  EXPECT_TRUE(fs::exists(cacheDir / "alb_Legacy Album_Solo Artist.png"));
  EXPECT_TRUE(fs::exists(cacheDir / (artOpt->artHash + ".png")));
}

TEST_F(MetadataArtTest, ExtractsArtworkFromOpusXiphComment) {
  adapters::TagLibMetadataAdapter adapter;
  std::string samithaPath =
      "/home/shamal/Music/newAud/Laa Sanda Aye Payala - Samitha "
      "Mudunkotuwa/Laa Sanda Aye Payala - Samitha Mudunkotuwa.opus";
  if (fs::exists(samithaPath)) {
    auto art = adapter.extractArtwork(samithaPath);
    ASSERT_TRUE(art.has_value());
    EXPECT_EQ(art->data.size(), 61937u);
    EXPECT_EQ(art->mimeType, "image/jpeg");
    EXPECT_EQ(art->artHash, "dec63f7ec72ac9b2");
  }

  std::string sangeethPath =
      "/home/shamal/Music/newAud/Sangeeth Wijesuriya - Sangeeth Medley "
      "(Live)/Sangeeth Medley (Live).opus";
  if (fs::exists(sangeethPath)) {
    auto art = adapter.extractArtwork(sangeethPath);
    ASSERT_TRUE(art.has_value());
    EXPECT_EQ(art->data.size(), 1458244u);
    EXPECT_EQ(art->mimeType, "image/png");
    EXPECT_EQ(art->artHash, "3e7dace7273c5cba");
  }
}

TEST_F(MetadataArtTest, ArtistImageManagerInitializationAndServices) {
  QString cacheDir = QString::fromStdString((m_testDir / "artists").string());
  adapters::ArtistImageManager manager(cacheDir);

  EXPECT_EQ(manager.cacheDir(), cacheDir);
  EXPECT_TRUE(manager.isOnlineFetchingEnabled());

  QStringList services = manager.registeredServiceNames();
  ASSERT_FALSE(services.isEmpty());
  EXPECT_TRUE(services.contains("Deezer"));
}

TEST_F(MetadataArtTest, ArtistImageManagerDiskAndMemoryCaching) {
  QString cacheDir = QString::fromStdString((m_testDir / "artists").string());
  adapters::ArtistImageManager manager(cacheDir);

  QString artistName = "Queen";
  EXPECT_FALSE(manager.hasCachedImage(artistName));
  EXPECT_TRUE(manager.getCachedDiskPath(artistName).isEmpty());
  EXPECT_FALSE(manager.getCachedPixmap(artistName).has_value());

  // Create test image data
  auto imgBytes = createValidImageBytes();
  QByteArray qdata(reinterpret_cast<const char *>(imgBytes.data()),
                   static_cast<int>(imgBytes.size()));

  manager.cacheArtistImage(artistName, qdata);

  EXPECT_TRUE(manager.hasCachedImage(artistName));
  EXPECT_FALSE(manager.getCachedDiskPath(artistName).isEmpty());
  auto pixOpt = manager.getCachedPixmap(artistName);
  ASSERT_TRUE(pixOpt.has_value());
  EXPECT_FALSE(pixOpt->isNull());

  // Clear cache
  manager.clearCache();
  EXPECT_FALSE(manager.hasCachedImage(artistName));
  EXPECT_TRUE(manager.getCachedDiskPath(artistName).isEmpty());
}

TEST_F(MetadataArtTest, ArtistImageManagerSafeDiskFileName) {
  EXPECT_EQ(adapters::ArtistImageManager::safeDiskFileName("AC/DC"), "AC_DC");
  EXPECT_EQ(adapters::ArtistImageManager::safeDiskFileName("Guns N' Roses"),
            "Guns N' Roses");
  EXPECT_EQ(adapters::ArtistImageManager::safeDiskFileName("Artist: The Best?"),
            "Artist_ The Best_");
}

TEST_F(MetadataArtTest, ArtistArtImageProviderResolutionAndFallback) {
  QString cacheDir = QString::fromStdString((m_testDir / "artists").string());
  adapters::ArtistImageManager manager(cacheDir);
  manager.setOnlineFetchingEnabled(false); // Offline test mode

  adapters::ArtistArtImageProvider provider(&manager);

  QSize sz;
  // Unknown or uncached artist should return null pixmap (fallback to vector
  // icon)
  QPixmap nullPix =
      provider.requestPixmap("NonExistentArtist", &sz, QSize(100, 100));
  EXPECT_TRUE(nullPix.isNull());

  // Cache an artist image
  auto imgBytes = createValidImageBytes();
  QByteArray qdata(reinterpret_cast<const char *>(imgBytes.data()),
                   static_cast<int>(imgBytes.size()));
  manager.cacheArtistImage("The Beatles", qdata);

  // Request cached artist with query string revision
  QPixmap loadedPix =
      provider.requestPixmap("The%20Beatles?v=2", &sz, QSize(100, 100));
  EXPECT_FALSE(loadedPix.isNull());
}

TEST_F(MetadataArtTest, CueSheetParserTimestampAndRollover) {
  // Test basic timestamp parsing
  EXPECT_EQ(adapters::CueSheetParser::parseIndexTimestampMs("00:00:00"), 0u);
  // 01:23:45 -> (1*60 + 23)*1000 + 45*1000/75 = 83000 + 600 = 83600 ms
  EXPECT_EQ(adapters::CueSheetParser::parseIndexTimestampMs("01:23:45"),
            83600u);

  // Test CUE sheet with rollover past 60 minutes
  std::string cueContent = "PERFORMER \"Live Artist\"\n"
                           "TITLE \"Concert\"\n"
                           "FILE \"concert.flac\" WAVE\n"
                           "  TRACK 01 AUDIO\n"
                           "    TITLE \"Track 1\"\n"
                           "    INDEX 01 55:00:00\n"
                           "  TRACK 02 AUDIO\n"
                           "    TITLE \"Track 2\"\n"
                           "    INDEX 01 05:00:00\n";

  auto tracks = adapters::CueSheetParser::parseString(
      cueContent, "/music/concert.flac", 7200000);
  ASSERT_EQ(tracks.size(), 2u);
  EXPECT_EQ(tracks[0].title, "Track 1");
  EXPECT_EQ(tracks[0].startTimeMs, 55u * 60u * 1000u); // 3,300,000 ms
  EXPECT_EQ(tracks[1].title, "Track 2");
  // Track 2 rolled over 60 mins -> 60*60*1000 + 5*60*1000 = 3,900,000 ms
  EXPECT_EQ(tracks[1].startTimeMs, (60u + 5u) * 60u * 1000u);
  EXPECT_GT(tracks[1].startTimeMs, tracks[0].startTimeMs);
  EXPECT_EQ(tracks[0].durationMs,
            tracks[1].startTimeMs - tracks[0].startTimeMs);
}

TEST_F(MetadataArtTest, CueSheetParserCompanionResolution) {
  fs::path albumDir = m_testDir / "cue_album";
  fs::create_directories(albumDir);

  fs::path companion = albumDir / "Tribute_Live.m4a";
  std::vector<uint8_t> dummyData = {1, 2, 3, 4};
  writeDummyFile(companion, dummyData);

  fs::path cuePath = albumDir / "Tribute_Live.cue";
  std::string cueContent = "FILE \"output_video.mp4\" WAVE\n"
                           "  TRACK 01 AUDIO\n"
                           "    TITLE \"Opening\"\n"
                           "    INDEX 01 00:00:00\n";
  std::ofstream ofs(cuePath);
  ofs << cueContent;
  ofs.close();

  std::string resolved = adapters::CueSheetParser::resolveAudioFile(
      cuePath.string(), "output_video.mp4");
  EXPECT_EQ(resolved, companion.string());
}

TEST_F(MetadataArtTest, TagLibSupportsCueFormatAndExtractMultiple) {
  adapters::TagLibMetadataAdapter adapter;
  EXPECT_TRUE(adapter.supportsFormat(".cue"));
  EXPECT_TRUE(adapter.supportsFormat("CUE"));
  EXPECT_TRUE(adapter.supportsFormat(".CUE"));

  fs::path albumDir = m_testDir / "cue_multi";
  fs::create_directories(albumDir);
  fs::path audioPath = albumDir / "album.flac";
  std::vector<uint8_t> dummyAudio = {1, 2, 3, 4};
  writeDummyFile(audioPath, dummyAudio);

  fs::path cuePath = albumDir / "album.cue";
  std::string cueContent = "PERFORMER \"Test Artist\"\n"
                           "TITLE \"Test Album\"\n"
                           "FILE \"album.flac\" WAVE\n"
                           "  TRACK 01 AUDIO\n"
                           "    TITLE \"Track 1\"\n"
                           "    INDEX 01 00:00:00\n"
                           "  TRACK 02 AUDIO\n"
                           "    TITLE \"Track 2\"\n"
                           "    INDEX 01 03:00:00\n";
  std::ofstream ofs(cuePath);
  ofs << cueContent;
  ofs.close();

  auto multi = adapter.extractMultiple(cuePath.string());
  ASSERT_EQ(multi.size(), 2u);
  EXPECT_TRUE(multi[0].isVirtualTrack);
  EXPECT_TRUE(multi[1].isVirtualTrack);
  EXPECT_EQ(multi[0].title, "Track 1");
  EXPECT_EQ(multi[1].title, "Track 2");
  EXPECT_EQ(multi[0].artist, "Test Artist");
  EXPECT_EQ(multi[0].album, "Test Album");
}

TEST_F(MetadataArtTest, PlayerServiceVirtualTrackSeekAndPosition) {
  auto mockAudio = std::make_shared<tests::MockAudioEnginePort>();
  core::PlayerService player(mockAudio);

  core::Track virtualTrack;
  virtualTrack.id = "cue_trk_2";
  virtualTrack.filePath = "/music/album.flac#cue:2";
  virtualTrack.title = "Second Track";
  virtualTrack.isVirtualTrack = true;
  virtualTrack.startTimeMs = 60000; // 1:00
  virtualTrack.endTimeMs = 240000;  // 4:00
  virtualTrack.durationMs = 180000; // 3:00

  player.play(virtualTrack);

  // Audio engine should load file and seek to startTimeMs
  EXPECT_EQ(mockAudio->m_loadedFilePath, virtualTrack.filePath);
  EXPECT_EQ(mockAudio->m_positionMs, 60000u);
  EXPECT_TRUE(player.isPlaying());

  // Seeking to relative 30s within track should seek engine to 90s
  player.seek(30000);
  EXPECT_EQ(mockAudio->m_positionMs, 90000u);

  // Position query when engine is at 75s (15s into track)
  mockAudio->m_positionMs = 75000;
  EXPECT_EQ(player.getPositionMs(), 15000u);

  // Track duration should report virtual track duration (180s), not full
  // container
  EXPECT_EQ(player.getDurationMs(), 180000u);
}

TEST_F(MetadataArtTest, PlayerServiceNativeVirtualTrackNoDoubleOffset) {
  struct NativeVirtualMockEngine : public tests::MockAudioEnginePort {
    uint64_t m_loadedStartMs{0};
    uint64_t m_loadedDurationMs{0};
    int m_seekCalls{0};

    bool supportsNativeVirtualTracks() const override { return true; }
    bool load(const std::string &filePath, uint64_t startTimeMs,
              uint64_t durationMs) override {
      m_loadedFilePath = filePath;
      m_loadedStartMs = startTimeMs;
      m_loadedDurationMs = durationMs;
      m_positionMs = 0;
      return true;
    }
    bool seek(uint64_t positionMs) override {
      ++m_seekCalls;
      return tests::MockAudioEnginePort::seek(positionMs);
    }
  };

  auto mockAudio = std::make_shared<NativeVirtualMockEngine>();
  core::PlayerService player(mockAudio);

  core::Track track3;
  track3.id = "cue_trk_3";
  track3.filePath = "/music/album.flac#cue:3";
  track3.title = "Third Track";
  track3.isVirtualTrack = true;
  track3.startTimeMs = 120000;
  track3.endTimeMs = 300000;
  track3.durationMs = 180000;

  player.play(track3);

  EXPECT_EQ(mockAudio->m_loadedFilePath, track3.filePath);
  EXPECT_EQ(mockAudio->m_loadedStartMs, 120000u);
  EXPECT_EQ(mockAudio->m_loadedDurationMs, 180000u);
  EXPECT_EQ(mockAudio->m_seekCalls, 0);
  EXPECT_EQ(player.getPositionMs(), 0u);
  EXPECT_EQ(player.getDurationMs(), 180000u);

  // Seek and position queries remain track-relative without double-offsetting
  player.seek(30000);
  EXPECT_EQ(mockAudio->m_positionMs, 30000u);
  mockAudio->m_positionMs = 45000;
  EXPECT_EQ(player.getPositionMs(), 45000u);

  // Session restore passes relative position without adding startTimeMs
  mockAudio->m_seekCalls = 0;
  player.restoreSession(track3, 15000, {}, {}, 0, {}, true);
  EXPECT_EQ(mockAudio->m_loadedStartMs, 120000u);
  EXPECT_EQ(mockAudio->m_seekCalls, 1);
  EXPECT_EQ(mockAudio->m_positionMs, 15000u);
}

TEST_F(MetadataArtTest, CueSheetParserCompanionResolutionSupportsWiderFormats) {
  fs::path albumDir = m_testDir / "cue_wider_album";
  fs::create_directories(albumDir);

  fs::path cafCompanion = albumDir / "HiRes_Live.caf";
  writeDummyFile(cafCompanion, {1, 2, 3, 4});

  fs::path cafCuePath = albumDir / "HiRes_Live.cue";
  {
    std::ofstream ofs(cafCuePath);
    ofs << "FILE \"missing_source.wav\" WAVE\n"
           "  TRACK 01 AUDIO\n"
           "    TITLE \"Opening\"\n"
           "    INDEX 01 00:00:00\n";
  }

  EXPECT_EQ(adapters::CueSheetParser::resolveAudioFile(cafCuePath.string(),
                                                       "missing_source.wav"),
            cafCompanion.string());

  fs::path ttaDir = m_testDir / "cue_tta_album";
  fs::create_directories(ttaDir);
  fs::path ttaCompanion = ttaDir / "CDImage.tta";
  writeDummyFile(ttaCompanion, {1, 2, 3, 4});

  fs::path ttaCuePath = ttaDir / "CDImage.cue";
  {
    std::ofstream ofs(ttaCuePath);
    ofs << "FILE \"CDImage.wav\" WAVE\n"
           "  TRACK 01 AUDIO\n"
           "    TITLE \"Track 01\"\n"
           "    INDEX 01 00:00:00\n";
  }

  EXPECT_EQ(adapters::CueSheetParser::resolveAudioFile(ttaCuePath.string(),
                                                       "CDImage.wav"),
            ttaCompanion.string());
}

TEST_F(MetadataArtTest, CueSheetUpdateWritesAtomicallyWithBackup) {
  fs::path albumDir = m_testDir / "cue_edit_album";
  fs::path backupDir = m_testDir / "cue_backups";
  fs::create_directories(albumDir);

  fs::path audioPath = albumDir / "Album.flac";
  writeDummyFile(audioPath, {1, 2, 3, 4});

  fs::path cuePath = albumDir / "Album.cue";
  const std::string originalCue =
      "REM GENRE Rock\n"
      "REM DATE 1999\n"
      "PERFORMER \"Old Band\"\n"
      "TITLE \"Old Album\"\n"
      "FILE \"Album.flac\" WAVE\n"
      "  TRACK 01 AUDIO\n"
      "    TITLE \"First\"\n"
      "    PERFORMER \"Old Band\"\n"
      "    INDEX 01 00:00:00\n"
      "  TRACK 02 AUDIO\n"
      "    TITLE \"Second\"\n"
      "    PERFORMER \"Old Band\"\n"
      "    INDEX 00 03:00:00\n"
      "    INDEX 01 03:02:00\n";
  {
    std::ofstream ofs(cuePath, std::ios::binary);
    ofs << originalCue;
  }

  std::unordered_map<std::string, std::string> updates = {
      {"title", "Renamed Second"},
      {"artist", "Guest Performer"},
      {"album", "Remastered Album"},
      {"year", "2024"},
      {"genre", "Jazz"}};
  std::string err;
  ASSERT_TRUE(adapters::CueSheetParser::updateCueTrackTags(
      cuePath.string(), 2, updates, backupDir.string(), &err))
      << err;

  // Original backup saved once under backupDir
  bool foundBackup = false;
  for (const auto &entry : fs::directory_iterator(backupDir)) {
    if (entry.path().extension() == ".orig") {
      foundBackup = true;
      std::ifstream bif(entry.path(), std::ios::binary);
      std::string backupContent((std::istreambuf_iterator<char>(bif)),
                                std::istreambuf_iterator<char>());
      EXPECT_EQ(backupContent, originalCue);
    }
  }
  EXPECT_TRUE(foundBackup);

  // Parsed virtual tracks reflect edits and preserve INDEX timestamps
  auto parsed = adapters::CueSheetParser::parseFile(cuePath.string(), 400000);
  ASSERT_EQ(parsed.size(), 2u);
  EXPECT_EQ(parsed[0].album, "Remastered Album");
  EXPECT_EQ(parsed[0].genre, "Jazz");
  EXPECT_EQ(parsed[0].year, 2024u);
  EXPECT_EQ(parsed[0].title, "First");
  EXPECT_EQ(parsed[1].title, "Renamed Second");
  EXPECT_EQ(parsed[1].artist, "Guest Performer");
  EXPECT_EQ(parsed[1].startTimeMs, 182000u);
  EXPECT_EQ(parsed[0].endTimeMs, 180000u);
}

TEST_F(MetadataArtTest, TagLibWriteCoverArtRoundTripAndCueSupport) {
  ensureMetadataTestGuiApp();

  // Build a valid tiny PNG image buffer via QImage
  QImage img(16, 16, QImage::Format_RGBA8888);
  img.fill(QColor(220, 60, 80, 255));
  QByteArray pngBytes;
  {
    QBuffer buf(&pngBytes);
    ASSERT_TRUE(buf.open(QIODevice::WriteOnly));
    ASSERT_TRUE(img.save(&buf, "PNG"));
  }
  std::vector<uint8_t> imgData(pngBytes.begin(), pngBytes.end());

  const std::vector<std::pair<std::string, std::string>> formats = {
      {"test.flac", "flac"}, {"test.mp3", "libmp3lame"},
      {"test.wav", "pcm_s16le"}, {"test.aiff", "pcm_s16be"},
      {"test.m4a", "aac"}, {"test.ogg", "libvorbis"}};

  adapters::TagLibMetadataAdapter adapter;
  adapter.setArtworkPriority(true);

  int testedCount = 0;
  for (const auto &[filename, codec] : formats) {
    fs::path outPath = m_testDir / filename;
    std::string cmd = "ffmpeg -y -loglevel error -f lavfi -i anullsrc=r=44100:cl=stereo -t 0.5 -c:a " +
                      codec + " \"" + outPath.string() + "\"";
    if (std::system(cmd.c_str()) != 0 || !fs::exists(outPath)) {
      continue; // Codec encoder may not be installed in this environment
    }
    ++testedCount;

    std::string err;
    EXPECT_TRUE(adapter.writeCoverArt(outPath.string(), imgData, "image/png", &err))
        << filename << ": " << err;

    auto art = adapter.extractArtwork(outPath.string());
    ASSERT_TRUE(art.has_value()) << filename;
    EXPECT_EQ(art->mimeType, "image/png") << filename;
    EXPECT_EQ(art->data, imgData) << filename;

    // Verify tag clearing works (comment + year + trackNumber)
    EXPECT_TRUE(adapter.writeTags(
        outPath.string(),
        {{"title", "Test Song"}, {"comment", "Note"}, {"year", "2020"}, {"trackNumber", "3"}},
        &err))
        << filename << ": " << err;
    EXPECT_TRUE(adapter.writeTags(
        outPath.string(),
        {{"comment", ""}, {"year", ""}, {"trackNumber", "0"}},
        &err))
        << filename << ": " << err;
    auto extracted = adapter.extract(outPath.string());
    ASSERT_TRUE(extracted.has_value()) << filename;
    EXPECT_TRUE(extracted->comment.empty()) << filename;
    EXPECT_EQ(extracted->year, 0u) << filename;
    EXPECT_EQ(extracted->trackNumber, 0u) << filename;

    // Remove artwork cleanly
    EXPECT_TRUE(adapter.removeCoverArt(outPath.string(), &err))
        << filename << ": " << err;
    auto removed = adapter.extractArtwork(outPath.string());
    EXPECT_FALSE(removed.has_value()) << filename;

    // Embedding via #cue:<n> path writes to container; writeTags rejects #cue:<n>
    const std::string cueVirtualPath = outPath.string() + "#cue:2";
    EXPECT_TRUE(adapter.writeCoverArt(cueVirtualPath, imgData, "image/png", &err))
        << filename << ": " << err;
    EXPECT_TRUE(adapter.extractArtwork(outPath.string()).has_value()) << filename;
    EXPECT_FALSE(adapter.writeTags(cueVirtualPath, {{"title", "No"}}, &err));
  }
  EXPECT_GT(testedCount, 0);
}

TEST_F(MetadataArtTest, SqliteAllowsClearingTrackComment) {
  adapters::SqliteDatabaseAdapter db;
  std::string dbPath = (m_testDir / "test_clear_comment.db").string();
  ASSERT_TRUE(db.initialize(dbPath));

  core::Track t;
  t.id = "trk_comment";
  t.filePath = "/music/comment.flac";
  t.title = "Song";
  t.artist = "Artist";
  t.album = "Album";
  t.comment = "Initial note";
  ASSERT_TRUE(db.saveTrack(t));

  t.comment.clear();
  ASSERT_TRUE(db.saveTrack(t));

  auto loaded = db.getTrackById("trk_comment");
  ASSERT_TRUE(loaded.has_value());
  EXPECT_TRUE(loaded->comment.empty());
}

TEST_F(MetadataArtTest, CoverArtArchiveParsesMusicBrainzJsonAndPrioritizesFrontCover) {
  const QByteArray sampleJson = R"JSON({
    "releases": [
      {
        "id": "rel-no-art",
        "title": "No Art Edition",
        "date": "2021-05-01",
        "country": "US",
        "track-count": 10,
        "artist-credit": [{"name": "Artist A"}],
        "media": [{"format": "CD"}],
        "cover-art-archive": {"front": false}
      },
      {
        "id": "rel-with-art",
        "title": "Cover Edition",
        "date": "2022",
        "country": "JP",
        "track-count": 12,
        "artist-credit": [{"name": "Artist A", "joinphrase": " & "}, {"name": "Artist B"}],
        "media": [{"format": "Vinyl"}],
        "cover-art-archive": {"front": true}
      }
    ]
  })JSON";

  const auto parsed =
      adapters::CoverArtArchiveService::parseMusicBrainzReleases(sampleJson);
  ASSERT_EQ(parsed.size(), 2);
  EXPECT_EQ(parsed[0].mbid, "rel-with-art");
  EXPECT_TRUE(parsed[0].hasFrontCover);
  EXPECT_EQ(parsed[0].artist, "Artist A & Artist B");
  EXPECT_EQ(parsed[0].year, "2022");
  EXPECT_EQ(parsed[0].country, "JP");
  EXPECT_EQ(parsed[0].format, "Vinyl");
  EXPECT_EQ(parsed[1].mbid, "rel-no-art");
}
