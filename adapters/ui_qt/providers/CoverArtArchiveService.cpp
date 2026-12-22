#include "CoverArtArchiveService.hpp"
#include "metadata/TagLibMetadataAdapter.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantMap>
#include <algorithm>

namespace adapters {

namespace {

constexpr const char *kUserAgent =
    "PicAudio/0.1.0 (https://github.com/ShamalLakshan/PicAudio)";
constexpr qint64 kMusicBrainzMinIntervalMs = 1150;
constexpr int kMaxSearchRetries = 3;
constexpr int kMaxAssetRetries = 1;

bool isRetryableHttpStatus(int statusCode) {
  return statusCode == 429 || statusCode == 502 || statusCode == 503 ||
         statusCode == 504;
}

int retryDelayMs(QNetworkReply *reply, int attempt) {
  if (reply) {
    const QByteArray ra = reply->rawHeader("Retry-After").trimmed();
    if (!ra.isEmpty()) {
      bool ok = false;
      const int sec = ra.toInt(&ok);
      if (ok && sec > 0) {
        return std::clamp(sec * 1000, 1000, 6000);
      }
    }
  }
  switch (attempt) {
  case 0:
    return 1500;
  case 1:
    return 2500;
  default:
    return 4000;
  }
}

QString friendlyNetworkError(QNetworkReply *reply, int statusCode,
                             const QString &serviceName) {
  if (statusCode == 503 || statusCode == 429) {
    return QStringLiteral(
               "%1 is temporarily busy (HTTP %2). Please try again in a moment.")
        .arg(serviceName)
        .arg(statusCode);
  }
  if (statusCode == 404) {
    return QStringLiteral("No matching artwork found on %1.").arg(serviceName);
  }
  if (statusCode >= 400) {
    return QStringLiteral("%1 returned HTTP %2.").arg(serviceName).arg(statusCode);
  }
  return QStringLiteral("%1 request failed: %2")
      .arg(serviceName,
           reply ? reply->errorString() : QStringLiteral("network error"));
}

} // namespace

CoverArtArchiveService::CoverArtArchiveService(QNetworkAccessManager *nam,
                                               QObject *parent)
    : QObject(parent), m_nam(nam) {
  if (!m_nam) {
    m_nam = new QNetworkAccessManager(this);
    m_ownsNam = true;
  }
}

CoverArtArchiveService::~CoverArtArchiveService() { cancel(); }

void CoverArtArchiveService::cancel() {
  ++m_generation;
  for (auto &reply : m_activeReplies) {
    if (reply) {
      reply->abort();
      reply->deleteLater();
    }
  }
  m_activeReplies.clear();
}

QString CoverArtArchiveService::escapeLuceneTerm(const QString &term) {
  QString out;
  out.reserve(term.size() + 4);
  for (QChar c : term) {
    if (c == '"' || c == '\\') {
      out.append('\\');
    }
    out.append(c);
  }
  return out;
}

QVector<CoverArtReleaseCandidate>
CoverArtArchiveService::parseMusicBrainzReleases(const QByteArray &json) {
  QVector<CoverArtReleaseCandidate> out;
  QJsonParseError err;
  const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject()) {
    return out;
  }

  const QJsonArray releases =
      doc.object().value(QStringLiteral("releases")).toArray();
  out.reserve(releases.size());

  for (const auto &val : releases) {
    if (!val.isObject()) {
      continue;
    }
    const QJsonObject obj = val.toObject();
    CoverArtReleaseCandidate c;
    c.mbid = obj.value(QStringLiteral("id")).toString().trimmed();
    if (c.mbid.isEmpty()) {
      continue;
    }
    c.title = obj.value(QStringLiteral("title")).toString().trimmed();

    const QJsonArray credits =
        obj.value(QStringLiteral("artist-credit")).toArray();
    QString artistStr;
    for (const auto &cr : credits) {
      if (!cr.isObject()) {
        continue;
      }
      const QJsonObject crObj = cr.toObject();
      artistStr += crObj.value(QStringLiteral("name")).toString();
      artistStr += crObj.value(QStringLiteral("joinphrase")).toString();
    }
    c.artist = artistStr.trimmed();

    const QString dateStr =
        obj.value(QStringLiteral("date")).toString().trimmed();
    if (dateStr.size() >= 4) {
      c.year = dateStr.left(4);
    }
    c.country = obj.value(QStringLiteral("country")).toString().trimmed();
    c.trackCount = obj.value(QStringLiteral("track-count")).toInt(0);

    const QJsonArray media = obj.value(QStringLiteral("media")).toArray();
    if (!media.isEmpty() && media.first().isObject()) {
      c.format = media.first()
                     .toObject()
                     .value(QStringLiteral("format"))
                     .toString()
                     .trimmed();
    }

    const QJsonObject caa =
        obj.value(QStringLiteral("cover-art-archive")).toObject();
    c.hasFrontCover = caa.value(QStringLiteral("front")).toBool(false);

    out.append(c);
  }

  std::stable_sort(out.begin(), out.end(),
                   [](const CoverArtReleaseCandidate &a,
                      const CoverArtReleaseCandidate &b) {
                     return a.hasFrontCover && !b.hasFrontCover;
                   });
  return out;
}

void CoverArtArchiveService::searchReleases(const QString &artist,
                                            const QString &album,
                                            const QString &title) {
  if (!m_enabled) {
    emit searchFailed(QStringLiteral(
        "Online Cover Art Archive lookup is disabled in Preferences."));
    return;
  }

  const QString cleanArtist = artist.trimmed();
  const QString cleanAlbum = album.trimmed();
  const QString cleanTitle = title.trimmed();

  QStringList parts;
  if (!cleanArtist.isEmpty() &&
      cleanArtist.compare(QStringLiteral("Unknown Artist"),
                          Qt::CaseInsensitive) != 0) {
    parts.append(
        QStringLiteral("artist:\"%1\"").arg(escapeLuceneTerm(cleanArtist)));
  }
  if (!cleanAlbum.isEmpty() &&
      cleanAlbum.compare(QStringLiteral("Unknown Album"),
                         Qt::CaseInsensitive) != 0) {
    parts.append(
        QStringLiteral("release:\"%1\"").arg(escapeLuceneTerm(cleanAlbum)));
  } else if (!cleanTitle.isEmpty()) {
    parts.append(
        QStringLiteral("recording:\"%1\"").arg(escapeLuceneTerm(cleanTitle)));
  }

  if (parts.isEmpty()) {
    emit searchFailed(
        QStringLiteral("Enter an artist or album name to search."));
    return;
  }

  cancel();
  const int gen = m_generation;
  emit searchStarted();

  const QString queryStr = parts.join(QStringLiteral(" AND "));
  auto startAttempt = [this, queryStr, gen]() {
    executeSearchAttempt(queryStr, gen, 0);
  };

  if (m_rateTimer.isValid() &&
      m_rateTimer.elapsed() < kMusicBrainzMinIntervalMs) {
    const int waitMs =
        static_cast<int>(kMusicBrainzMinIntervalMs - m_rateTimer.elapsed());
    QTimer::singleShot(waitMs, this, startAttempt);
  } else {
    startAttempt();
  }
}

void CoverArtArchiveService::executeSearchAttempt(const QString &queryStr,
                                                  int generation, int attempt) {
  if (generation != m_generation || !m_nam) {
    return;
  }
  m_rateTimer.start();

  QUrl url(QStringLiteral("https://musicbrainz.org/ws/2/release/"));
  QUrlQuery q;
  q.addQueryItem(QStringLiteral("query"), queryStr);
  q.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
  q.addQueryItem(QStringLiteral("limit"), QStringLiteral("10"));
  url.setQuery(q);

  QNetworkRequest req(url);
  req.setHeader(QNetworkRequest::UserAgentHeader,
                QString::fromLatin1(kUserAgent));
  req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                   QNetworkRequest::NoLessSafeRedirectPolicy);
  req.setTransferTimeout(12000);

  QNetworkReply *reply = m_nam->get(req);
  m_activeReplies.append(reply);

  connect(reply, &QNetworkReply::finished, this,
          [this, reply, queryStr, generation, attempt]() {
            reply->deleteLater();
            if (generation != m_generation) {
              return;
            }
            const int statusCode =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)
                    .toInt();

            if (reply->error() != QNetworkReply::NoError) {
              if (isRetryableHttpStatus(statusCode) &&
                  attempt < kMaxSearchRetries) {
                const int delayMs = retryDelayMs(reply, attempt);
                emit searchStatus(
                    QStringLiteral("MusicBrainz is busy (HTTP %1) — retrying (%2/%3)...")
                        .arg(statusCode)
                        .arg(attempt + 1)
                        .arg(kMaxSearchRetries));
                QTimer::singleShot(delayMs, this,
                                   [this, queryStr, generation, attempt]() {
                                     executeSearchAttempt(queryStr, generation,
                                                          attempt + 1);
                                   });
                return;
              }
              emit searchFailed(friendlyNetworkError(
                  reply, statusCode, QStringLiteral("MusicBrainz")));
              return;
            }

            const auto candidates = parseMusicBrainzReleases(reply->readAll());
            QVariantList results;
            int thumbQueued = 0;
            for (const auto &c : candidates) {
              if (results.size() >= 8) {
                break;
              }
              QVariantMap m;
              m[QStringLiteral("mbid")] = c.mbid;
              m[QStringLiteral("title")] = c.title;
              m[QStringLiteral("artist")] = c.artist;
              m[QStringLiteral("year")] = c.year;
              m[QStringLiteral("country")] = c.country;
              m[QStringLiteral("format")] = c.format;
              m[QStringLiteral("trackCount")] = c.trackCount;
              m[QStringLiteral("hasFrontCover")] = c.hasFrontCover;
              m[QStringLiteral("thumbnailUrl")] = QString();
              results.append(m);

              if (c.hasFrontCover || thumbQueued < 4) {
                fetchThumbnail(c.mbid, generation, 0);
                ++thumbQueued;
              }
            }

            emit searchResultsReady(results);
          });
}

void CoverArtArchiveService::fetchThumbnail(const QString &mbid, int generation,
                                            int attempt) {
  if (mbid.isEmpty() || !m_nam || generation != m_generation) {
    return;
  }
  const QUrl url(
      QStringLiteral("https://coverartarchive.org/release/%1/front-250")
          .arg(mbid));
  QNetworkRequest req(url);
  req.setHeader(QNetworkRequest::UserAgentHeader,
                QString::fromLatin1(kUserAgent));
  req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                   QNetworkRequest::NoLessSafeRedirectPolicy);
  req.setTransferTimeout(10000);

  QNetworkReply *reply = m_nam->get(req);
  m_activeReplies.append(reply);

  connect(reply, &QNetworkReply::finished, this,
          [this, reply, mbid, generation, attempt]() {
            reply->deleteLater();
            if (generation != m_generation) {
              return;
            }
            if (reply->error() != QNetworkReply::NoError) {
              const int statusCode =
                  reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)
                      .toInt();
              if (isRetryableHttpStatus(statusCode) &&
                  attempt < kMaxAssetRetries) {
                const int delayMs = retryDelayMs(reply, attempt);
                QTimer::singleShot(delayMs, this, [this, mbid, generation, attempt]() {
                  fetchThumbnail(mbid, generation, attempt + 1);
                });
              }
              return;
            }
            const QByteArray bytes = reply->readAll();
            if (bytes.isEmpty()) {
              return;
            }
            const std::string mime = TagLibMetadataAdapter::detectMimeType(
                reinterpret_cast<const uint8_t *>(bytes.constData()),
                static_cast<size_t>(bytes.size()));
            const QString dataUrl =
                QStringLiteral("data:%1;base64,%2")
                    .arg(QString::fromStdString(mime),
                         QString::fromLatin1(bytes.toBase64()));
            emit thumbnailReady(mbid, dataUrl);
          });
}

void CoverArtArchiveService::downloadFullArtwork(const QString &mbid) {
  if (mbid.trimmed().isEmpty() || !m_nam) {
    emit artworkDownloadFailed(mbid, QStringLiteral("Invalid release ID."));
    return;
  }
  const int gen = m_generation;
  const QString primary =
      QStringLiteral("https://coverartarchive.org/release/%1/front-1200")
          .arg(mbid);
  const QString fallback =
      QStringLiteral("https://coverartarchive.org/release/%1/front").arg(mbid);
  downloadUrlWithFallback(mbid, primary, fallback, gen, 0);
}

void CoverArtArchiveService::downloadUrlWithFallback(
    const QString &mbid, const QString &primaryUrl, const QString &fallbackUrl,
    int generation, int attempt) {
  if (generation != m_generation || !m_nam) {
    return;
  }
  QNetworkRequest req((QUrl(primaryUrl)));
  req.setHeader(QNetworkRequest::UserAgentHeader,
                QString::fromLatin1(kUserAgent));
  req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                   QNetworkRequest::NoLessSafeRedirectPolicy);
  req.setTransferTimeout(15000);

  QNetworkReply *reply = m_nam->get(req);
  m_activeReplies.append(reply);

  connect(reply, &QNetworkReply::finished, this,
          [this, reply, mbid, primaryUrl, fallbackUrl, generation, attempt]() {
            reply->deleteLater();
            if (generation != m_generation) {
              return;
            }
            if (reply->error() != QNetworkReply::NoError) {
              const int statusCode =
                  reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)
                      .toInt();
              if (isRetryableHttpStatus(statusCode) &&
                  attempt < kMaxAssetRetries) {
                const int delayMs = retryDelayMs(reply, attempt);
                QTimer::singleShot(
                    delayMs, this,
                    [this, mbid, primaryUrl, fallbackUrl, generation, attempt]() {
                      downloadUrlWithFallback(mbid, primaryUrl, fallbackUrl,
                                              generation, attempt + 1);
                    });
                return;
              }
              if (!fallbackUrl.isEmpty()) {
                downloadUrlWithFallback(mbid, fallbackUrl, QString(),
                                        generation, 0);
                return;
              }
              emit artworkDownloadFailed(
                  mbid,
                  friendlyNetworkError(reply, statusCode,
                                       QStringLiteral("Cover Art Archive")));
              return;
            }
            const QByteArray bytes = reply->readAll();
            if (bytes.isEmpty()) {
              emit artworkDownloadFailed(
                  mbid, QStringLiteral("Downloaded cover image was empty."));
              return;
            }
            const std::string mime = TagLibMetadataAdapter::detectMimeType(
                reinterpret_cast<const uint8_t *>(bytes.constData()),
                static_cast<size_t>(bytes.size()));
            emit artworkDownloaded(mbid, bytes, QString::fromStdString(mime));
          });
}

} // namespace adapters
