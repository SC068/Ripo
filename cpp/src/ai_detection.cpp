#include "ui_language.h"
#include "ai_detection.h"
#include <QtCore/QJsonDocument>
#include <QtCore/QFileInfo>
#include <QtCore/QSet>
#include <cmath>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtGui/QImageReader>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QHttpMultiPart>
#ifdef Q_OS_WIN
#include <windows.h>
#include <wincrypt.h>
#endif
namespace Foldera {
std::optional<double> aiProbability(const QJsonObject& row) {
    if(!row.value("ai_score").isDouble()||row.value("is_folder").toBool()) return {};
    const double score=row.value("ai_score").toDouble();
    if(!std::isfinite(score)||score<0||score>1||row.value("ai_mtime_ns")!=row.value("mtime_ns")||row.value("ai_size")!=row.value("size")) return {};
    return score;
}

QString protectAiSecret(const QString& secret) {
    if(secret.isEmpty()) return {};
#ifdef Q_OS_WIN
    auto bytes=secret.toUtf8();DATA_BLOB input{DWORD(bytes.size()),reinterpret_cast<BYTE*>(bytes.data())},output{};
    if(!CryptProtectData(&input,L"Ripo Sightengine",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&output)) throw Error(Foldera::I18n::text("ui.5cbf0decf8ad"));
    const auto result=QByteArray(reinterpret_cast<char*>(output.pbData),output.cbData).toBase64();LocalFree(output.pbData);return QString::fromLatin1(result);
#else
    throw Error(Foldera::I18n::text("ui.56e3bbed6b5a"));
#endif
}
QString unprotectAiSecret(const QString& encrypted) {
    if(encrypted.isEmpty()) return {};
#ifdef Q_OS_WIN
    auto bytes=QByteArray::fromBase64(encrypted.toLatin1());DATA_BLOB input{DWORD(bytes.size()),reinterpret_cast<BYTE*>(bytes.data())},output{};
    if(!CryptUnprotectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&output)) return {};
    const auto result=QString::fromUtf8(reinterpret_cast<char*>(output.pbData),output.cbData);LocalFree(output.pbData);return result;
#else
    return {};
#endif
}
double sightengineProbability(const QByteArray& response) {
    QJsonParseError error;const auto document=QJsonDocument::fromJson(response,&error);
    if(error.error!=QJsonParseError::NoError||!document.isObject()) throw Error(Foldera::I18n::text("ui.a3f910422fb3"));
    const auto object=document.object();
    // Do not expose upstream messages: they may echo credentials or request data.
    if(object.value("status")!="success") throw Error(Foldera::I18n::text("ui.1c44608fcb61"));
    const auto value=object.value("type").toObject().value("ai_generated");const double score=value.toDouble(-1);
    if(!value.isDouble()||!std::isfinite(score)||score<0||score>1) throw Error(Foldera::I18n::text("ui.65eab7fc9515"));
    return score;
}
QList<SightengineCredentials> sightengineCredentials(QSettings& settings) {
    QList<SightengineCredentials> result;
    auto add=[&](const QString& user,const QString& encrypted) {const auto secret=unprotectAiSecret(encrypted);if(user.trimmed().isEmpty()||secret.isEmpty()) return;for(const auto& item:result) if(item.user==user&&item.secret==secret) return;result.append({user,secret});};
    if(settings.contains("ai/sightengine_accounts")) {for(const auto& value:settings.value("ai/sightengine_accounts").toList()) {const auto item=value.toMap();add(item.value("user").toString(),item.value("secret").toString());}}
    else add(settings.value("ai/sightengine_user").toString(),settings.value("ai/sightengine_secret").toString());
    return result;
}
void saveSightengineCredentials(QSettings& settings,const QList<SightengineCredentials>& credentials) {
    QVariantList encrypted;QSet<QString> seen;
    for(const auto& item:credentials) {
        const auto user=item.user.trimmed(),secret=item.secret.trimmed();if(user.isEmpty()&&secret.isEmpty()) continue;
        if(user.isEmpty()||secret.isEmpty()) throw Error(Foldera::I18n::text("ui.83df337f1a8e"));
        const auto identity=user+QChar(0)+secret;if(seen.contains(identity)) continue;seen.insert(identity);
        encrypted.append(QVariantMap{{"user",user},{"secret",protectAiSecret(secret)}});
    }
    settings.setValue("ai/sightengine_accounts",encrypted);settings.remove("ai/sightengine_user");settings.remove("ai/sightengine_secret");settings.remove("ai/provider");settings.sync();
    if(settings.status()!=QSettings::NoError) throw Error(Foldera::I18n::text("ui.b707f3653910"));
}
QString aiDetectionSkipReason(const QJsonObject& row,const QString& path) {
    if(row.value("kind")!="image"||row.value("hidden").toInt())return Foldera::I18n::text("ui.bb13e3fb022c");QFile file(path);if(!file.open(QIODevice::ReadOnly))return Foldera::I18n::text("ui.03854dd7415a");if(file.size()<=0||file.size()>12*1024*1024)return Foldera::I18n::text("ui.2ff2e4042274");QImageReader reader(path);const auto format=reader.format().toLower();if(reader.supportsAnimation())return Foldera::I18n::text("ui.202dbb78dadf");if(!(format=="jpeg"||format=="png"||format=="webp"||format=="bmp"))return Foldera::I18n::text("ui.b21d7b2bc7af");return {};
}
QJsonObject detectSightengineImages(Catalog& catalog,const QJsonArray& ids,const QList<SightengineCredentials>& credentials,const FileTask& task,const std::function<void(qint64,double)>& scored,const SightengineRequest& request) {
    QList<SightengineCredentials> accounts;for(const auto& item:credentials) {if(item.user.trimmed().isEmpty()||item.secret.trimmed().isEmpty()) continue;bool duplicate=false;for(const auto& existing:accounts) if(existing.user==item.user&&existing.secret==item.secret) duplicate=true;if(!duplicate) accounts.append(item);}
    if(accounts.isEmpty()) throw Error(Foldera::I18n::text("ui.47d7c1fceb8f"));
    int active=0;
    QNetworkAccessManager manager;QSet<qint64> seen;int complete=0,failed=0;QElapsedTimer pacing;
    try {for(const auto& value:ids) {
        task.check();const auto id=value.toInteger();if(seen.contains(id)) continue;seen.insert(id);
        const auto before=catalog.asset(id);const auto path=catalog.pathFor(before);QFile file(path);QImageReader reader(path);const auto format=reader.format().toLower();
        if(!aiDetectionSkipReason(before,path).isEmpty()||!file.open(QIODevice::ReadOnly)) {
            ++failed;task.progress(Foldera::I18n::text("ui.d60476b005bf"));continue;
        }
        auto upload=[&](const SightengineCredentials& credentials) -> double {
        while(pacing.isValid()&&pacing.elapsed()<1100) {task.check();QEventLoop wait;QTimer::singleShot(50,&wait,&QEventLoop::quit);wait.exec();}
        task.check();
        auto* multipart=new QHttpMultiPart(QHttpMultiPart::FormDataType);
        auto field=[&](const QByteArray& name,const QByteArray& body) {QHttpPart part;part.setHeader(QNetworkRequest::ContentDispositionHeader,QString::fromLatin1("form-data; name=\"")+QString::fromLatin1(name)+"\"");part.setBody(body);multipart->append(part);};
        field("models","genai");field("api_user",credentials.user.toUtf8());field("api_secret",credentials.secret.toUtf8());
        QHttpPart media;media.setHeader(QNetworkRequest::ContentDispositionHeader,"form-data; name=\"media\"; filename=\"image."+QString::fromLatin1(format)+"\"");media.setHeader(QNetworkRequest::ContentTypeHeader,"image/"+QString::fromLatin1(format));media.setBodyDevice(&file);multipart->append(media);
        QNetworkRequest request(QUrl("https://api.sightengine.com/1.0/check.json"));request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);request.setTransferTimeout(60000);
        pacing.start();auto* reply=manager.post(request,multipart);multipart->setParent(reply);
        QEventLoop loop;QTimer poll,timeout;poll.setInterval(50);timeout.setSingleShot(true);bool cancelled=false,timedOut=false,tooLarge=false;
        QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
        QObject::connect(&poll,&QTimer::timeout,&loop,[&] {if(task.cancelled()) {cancelled=true;reply->abort();}});
        QObject::connect(&timeout,&QTimer::timeout,&loop,[&] {timedOut=true;reply->abort();});
        QObject::connect(reply,&QNetworkReply::readyRead,&loop,[&] {if(reply->bytesAvailable()>1024*1024) {tooLarge=true;reply->abort();}});
        poll.start();timeout.start(90000);if(!reply->isFinished()) loop.exec();poll.stop();timeout.stop();
        const auto status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();const auto networkError=reply->error();const auto response=reply->readAll();delete reply;
        if(cancelled) {task.check();throw Error(Foldera::I18n::text("ui.83f4727f2b46"));}
        if(timedOut) throw Error(Foldera::I18n::text("ui.729fa88e1e86"));
        if(tooLarge) throw Error(Foldera::I18n::text("ui.b9639d55009d"));
        if(status==401||status==403) throw Error(Foldera::I18n::text("ui.283a646aa308"));
        if(status==429||status==402) throw Error(Foldera::I18n::text("ui.03022bcd5300"));
        if(networkError!=QNetworkReply::NoError||status!=200) throw Error(Foldera::I18n::text("ui.13a5e8dd873f").arg(status));
        return sightengineProbability(response);
        };
        std::optional<double> detected;
        for(int attempt=0;attempt<accounts.size();++attempt) {
            task.check();const int candidate=(active+attempt)%accounts.size();
            task.progress(Foldera::I18n::text("ui.510b9102d15f").arg(seen.size()).arg(ids.size()));
            if(!file.seek(0)) throw Error(Foldera::I18n::text("ui.562647c86caf"));
            try {const double score=request?request(accounts[candidate],path,task):upload(accounts[candidate]);if(!std::isfinite(score)||score<0||score>1) throw Error(Foldera::I18n::text("ui.e12598e3425c"));detected=score;active=candidate;break;}
            catch(const std::exception&) {task.check();task.progress(Foldera::I18n::text("ui.60f1b8f3c78a"));}
        }
        if(!detected) throw Error(Foldera::I18n::text("ui.6e2f04e7f22b").arg(accounts.size()));
        const double score=*detected;task.check();const auto current=catalog.asset(id);
        if(current.isEmpty()||current.value("instance_id")!=before.value("instance_id")||current.value("root_id")!=before.value("root_id")||current.value("hidden").toInt()||current.value("mtime_ns")!=before.value("mtime_ns")||current.value("size")!=before.value("size")||catalog.pathFor(current)!=path||modifiedNs(path)!=before.value("mtime_ns").toInteger()||QFileInfo(path).size()!=before.value("size").toInteger()) {++failed;continue;}
        catalog.execute("UPDATE assets SET ai_score=?,ai_model=?,ai_mtime_ns=?,ai_size=? WHERE id=?",{score,"Sightengine/genai",before.value("mtime_ns"),before.value("size"),id});catalog.commit();++complete;
        if(scored) scored(id,score);
        task.progress(Foldera::I18n::text("ui.5f0c994f1c49").arg(seen.size()).arg(ids.size()).arg(score*100,0,'f',1));
    }
    }catch(const std::exception& error){return {{"count",complete},{"failed",failed},{"unprocessed",ids.size()-complete-failed},{"cancelled",task.cancelled()},{"error",task.cancelled()?QString():QString::fromUtf8(error.what())},{"silent_completion",true}};}
    return {{"count",complete},{"failed",failed},{"silent_completion",true}};
}

}
