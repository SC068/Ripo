#pragma once
#include "file_operations.h"
#include <QtCore/QSettings>
#include <QtCore/QUrl>
namespace Foldera {
struct AiTagSettings {
    QString baseUrl="https://api.openai.com/v1",apiKey,model;
    int minimum=5,maximum=20;
    int concurrency=10;
};
FOLDERA_API AiTagSettings aiTagSettings(QSettings& settings);
FOLDERA_API void saveAiTagSettings(QSettings& settings,const AiTagSettings& value);
FOLDERA_API QUrl aiTagEndpoint(const AiTagSettings& settings,const QString& resource);
FOLDERA_API QStringList aiTagModels(const AiTagSettings& settings,const FileTask& task={});
FOLDERA_API QJsonArray parseAiTags(const QByteArray& response,int minimum,int maximum,const QStringList& existingTags={});
FOLDERA_API QJsonArray parseAiTagMerge(const QByteArray& response,const QJsonArray& tags);
FOLDERA_API QJsonArray generateAiTagMerge(const AiTagSettings& settings,const QJsonArray& tags,int desiredCount,const FileTask& task={});
FOLDERA_API QJsonObject generateAiTags(Catalog& catalog,qint64 root,const QJsonArray& ids,const AiTagSettings& settings,const FileTask& task={});
}
