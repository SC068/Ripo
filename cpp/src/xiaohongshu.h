#pragma once
#include "file_operations.h"
#include <QtCore/QUrl>
namespace Foldera {
using XhsTransport = std::function<QUrl(const QUrl&,const QString&,qint64,const FileTask&)>;
FOLDERA_API bool xhsMediaUrl(const QUrl& url);
FOLDERA_API bool xhsNote(const QJsonObject& note);
FOLDERA_API QUrl xhsRequest(const QUrl& url,const QString& destination,qint64 limit,const FileTask& task);
FOLDERA_API QJsonObject downloadXiaohongshu(Catalog& catalog,const QJsonObject& note,qint64 root,
    const QString& folder,const FileTask& task={},XhsTransport transport=xhsRequest);
}
