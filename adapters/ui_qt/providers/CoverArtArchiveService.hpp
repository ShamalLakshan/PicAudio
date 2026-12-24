#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVector>

class QNetworkReply;

namespace adapters {

/** @brief Parsed MusicBrainz release candidate for Cover Art Archive lookup. */
struct CoverArtReleaseCandidate {
  QString mbid;
  QString title;
  QString artist;
  QString year;
  QString country;
  QString format;
  int trackCount{0};
  bool hasFrontCover{false};
};

/**
 * @brief Async MusicBrainz + Cover Art Archive lookup service.
 */
class CoverArtArchiveService : public QObject {
  Q_OBJECT
public:
  explicit CoverArtArchiveService(QNetworkAccessManager *nam = nullptr,
                                  QObject *parent = nullptr);
  ~CoverArtArchiveService() override;

  void setEnabled(bool enabled) { m_enabled = enabled; }
  [[nodiscard]] bool isEnabled() const { return m_enabled; }

  /** @brief Searches MusicBrainz releases and fetches Cover Art Archive thumbnails. */
  void searchReleases(const QString &artist, const QString &album,
                      const QString &title = QString());

  /** @brief Downloads full-resolution front cover art for a release MBID. */
  void downloadFullArtwork(const QString &mbid);

  /** @brief Aborts any active search or download requests. */
  void cancel();

  /** @brief Parses MusicBrainz WS/2 release search JSON payload. */
  static QVector<CoverArtReleaseCandidate>
  parseMusicBrainzReleases(const QByteArray &json);

signals:
  void searchStarted();
  void searchStatus(const QString &statusMessage);
  void searchResultsReady(const QVariantList &results);
  void thumbnailReady(const QString &mbid, const QString &dataUrl);
  void searchFailed(const QString &errorMessage);
  void artworkDownloaded(const QString &mbid, const QByteArray &data,
                         const QString &mimeType);
  void artworkDownloadFailed(const QString &mbid, const QString &errorMessage);

private:
  void executeSearchAttempt(const QString &queryStr, int generation,
                            int attempt);
  void fetchThumbnail(const QString &mbid, int generation, int attempt = 0);
  void downloadUrlWithFallback(const QString &mbid, const QString &primaryUrl,
                               const QString &fallbackUrl, int generation,
                               int attempt = 0);
  static QString escapeLuceneTerm(const QString &term);

  QNetworkAccessManager *m_nam{nullptr};
  bool m_ownsNam{false};
  bool m_enabled{true};
  int m_generation{0};
  QElapsedTimer m_rateTimer;
  QVector<QPointer<QNetworkReply>> m_activeReplies;
};

} // namespace adapters
