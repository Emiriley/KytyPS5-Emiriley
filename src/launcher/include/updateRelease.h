#ifndef UPDATE_RELEASE_H
#define UPDATE_RELEASE_H

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QUrl>

namespace UpdateRelease {

// The GitHub repository whose releases the launcher updates from: KytyPS5/KytyPS5 for official
// builds; an Emiriley build updates from its own repository (KYTY_BUILD_REPOSITORY).
[[nodiscard]] QString Repository();
// API and page addresses of that repository's releases; tags and asset names percent-encoded.
[[nodiscard]] QString LatestUrl();
[[nodiscard]] QString TagUrl(const QString& encoded_tag);
[[nodiscard]] QString PageUrl(const QString& encoded_tag);
[[nodiscard]] QString DownloadUrl(const QString& encoded_tag, const QString& encoded_asset);

struct Info {
	QString    tag;
	QUrl       page_url;
	QUrl       download_url;
	QByteArray sha256;
	qint64     size = 0;
	QDateTime  published_at;
	QString    error;
};

enum class VersionRelation { Current, Newer, Older, Unknown };

[[nodiscard]] QString         PlatformSuffix();
[[nodiscard]] Info            Parse(const QByteArray& data, const QString& platform_suffix);
[[nodiscard]] VersionRelation Compare(const Info& latest, const Info& current);

} // namespace UpdateRelease

#endif // UPDATE_RELEASE_H
