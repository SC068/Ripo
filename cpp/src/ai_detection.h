#pragma once
#include "file_operations.h"
#include <optional>
#include <QtCore/QSettings>
namespace Foldera {
FOLDERA_API std::optional<double> aiProbability(const QJsonObject& row);
struct SightengineCredentials {QString user,secret;};
FOLDERA_API QString protectAiSecret(const QString& secret);
FOLDERA_API QString unprotectAiSecret(const QString& encrypted);
FOLDERA_API QList<SightengineCredentials> sightengineCredentials(QSettings& settings);
FOLDERA_API void saveSightengineCredentials(QSettings& settings,const QList<SightengineCredentials>& credentials);
FOLDERA_API QString aiDetectionSkipReason(const QJsonObject& row,const QString& path);
using SightengineRequest=std::function<double(const SightengineCredentials&,const QString&,const FileTask&)>;
FOLDERA_API double sightengineProbability(const QByteArray& response);
FOLDERA_API QJsonObject detectSightengineImages(Catalog& catalog,const QJsonArray& ids,const QList<SightengineCredentials>& credentials,const FileTask& task={},const std::function<void(qint64,double)>& scored={},const SightengineRequest& request={});

}
