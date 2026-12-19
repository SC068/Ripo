#include "ui_language.h"
#include "clipboard_images.h"
#include "import_order.h"
#include "media_metadata.h"
#include "dds_image.h"
#include "avif_image.h"
#include <QtCore/QTemporaryFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QBuffer>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QMimeData>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtCore/QEventLoop>
#include <QtCore/QXmlStreamReader>
#include <QtGui/QImageReader>
#include <QtGui/QTextDocument>
#include <QtGui/QTextBlock>
#include <QtGui/QTextFragment>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace Foldera {
namespace {
constexpr qint64 downloadLimit=32*1024*1024;
QByteArray download(const QString& url,const FileTask& task) {
    QUrl address(url);if(!address.isValid()||(address.scheme()!="http"&&address.scheme()!="https")||address.host().isEmpty()) throw Error(Foldera::I18n::text("ui.95ca6f3753b9"));QNetworkAccessManager manager;QNetworkRequest request(address);request.setRawHeader("User-Agent","Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/130.0.0.0 Safari/537.36");auto referer=address;referer.setPath("/");referer.setQuery({});referer.setFragment({});request.setRawHeader("Referer",referer.toEncoded());request.setTransferTimeout(15000);
    auto* reply=manager.get(request);QByteArray content;QEventLoop loop;QString error;bool cancelled=false;QTimer poll;poll.setInterval(50);QObject::connect(&poll,&QTimer::timeout,&loop,[&]{if(task.cancelled()) {cancelled=true;reply->abort();}});
    auto read=[&]{const auto length=reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();if(length>downloadLimit) {error=Foldera::I18n::text("ui.d278f3d759b2");reply->abort();return;}content.append(reply->read(qMax(qint64(1),downloadLimit+1-content.size())));if(content.size()>downloadLimit) {error=Foldera::I18n::text("ui.d278f3d759b2");reply->abort();}};
    QObject::connect(reply,&QNetworkReply::readyRead,&loop,read);QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);poll.start();loop.exec();poll.stop();read();task.check();if(cancelled) throw Error(Foldera::I18n::text("ui.83f4727f2b46"));if(!error.isEmpty()) throw Error(error);const auto status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();if(status>=400) throw Error(Foldera::I18n::text("ui.6ba52f928a4a").arg(status));if(reply->error()!=QNetworkReply::NoError) throw Error(Foldera::I18n::text("ui.c5d5f6e24a9a")+reply->errorString());if(content.isEmpty()) throw Error(Foldera::I18n::text("ui.23ba2e35420a"));return content;
}
QString extensionFor(const QByteArray& content) {
    QBuffer buffer;buffer.setData(content);buffer.open(QIODevice::ReadOnly);QImageReader reader(&buffer);const auto format=QString::fromLatin1(reader.format()).toLower();const QMap<QString,QString> formats{{"jpeg","jpg"},{"png","png"},{"gif","gif"},{"webp","webp"},{"avif","avif"},{"bmp","bmp"},{"tiff","tiff"},{"ico","ico"},{"tga","tga"},{"dds","dds"}};if(formats.contains(format)&&reader.canRead()&&!reader.read().isNull()) return formats.value(format);
    if(content.startsWith("DDS ")||(content.size()>12&&content.mid(4,4)=="ftyp"&&(content.mid(8,4)=="avif"||content.mid(8,4)=="avis"))) {QTemporaryFile temporary;if(temporary.open()&&temporary.write(content)==content.size()&&temporary.flush()) {const bool dds=content.startsWith("DDS ");if(!(dds?readDdsImage(temporary.fileName()):readAvifImage(temporary.fileName())).isNull()) return dds?"dds":"avif";}}
    const auto upper=content.toUpper();if(!upper.contains("<!DOCTYPE")&&!upper.contains("<!ENTITY")) {QXmlStreamReader xml(content);while(!xml.atEnd()) {xml.readNext();if(xml.isStartElement()) {const bool svg=xml.name()=="svg"&&(xml.namespaceUri().isEmpty()||xml.namespaceUri()=="http://www.w3.org/2000/svg");if(!svg) break;while(!xml.atEnd()) xml.readNext();if(!xml.hasError()) return "svg";break;}}}
    throw Error(Foldera::I18n::text("ui.213cc572faa8"));
}
QString imageName(const ClipboardImage& item) {auto name=item.name;if(name.isEmpty()) {name=QFileInfo(QUrl(item.url).path(QUrl::FullyDecoded)).fileName();name.remove(QRegularExpression("\\.(png|jpe?g|gif|webp|avif|bmp|tiff?|ico|svg|tga|dds)$",QRegularExpression::CaseInsensitiveOption));}name.replace(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"),"_");name=name.left(100);while(name.startsWith(' ')||name.startsWith('.')) name.remove(0,1);while(name.endsWith(' ')||name.endsWith('.')) name.chop(1);if(name.isEmpty()) name=Foldera::I18n::text("ui.d1e1f85b8511");if(QRegularExpression("^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\\.|$)",QRegularExpression::CaseInsensitiveOption).match(name).hasMatch()) name=Foldera::I18n::text("ui.771d51be3589")+name;return name;}
QString identityFor(const QString& path) {
#ifdef Q_OS_WIN
    const auto native=QDir::toNativeSeparators(path);auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);if(handle==INVALID_HANDLE_VALUE) throw Error(Foldera::I18n::text("ui.cc9bb908f001")+path);BY_HANDLE_FILE_INFORMATION info{};const auto ok=GetFileInformationByHandle(handle,&info);CloseHandle(handle);if(!ok) throw Error(Foldera::I18n::text("ui.f2aec2cd6eed")+path);return QString::number(info.dwVolumeSerialNumber)+":"+QString::number((quint64(info.nFileIndexHigh)<<32)|info.nFileIndexLow);
#else
    Q_UNUSED(path);return {};
#endif
}
void indexImage(Catalog& catalog,const QString& path,const QString& base,qint64 root,const QString& source) {
    const auto rel=QDir(base).relativeFilePath(path);
    const auto mtime=modifiedNs(path),size=QFileInfo(path).size();
    const auto key=QString::number(root)+'/'+rel+'/'+QString::number(mtime)+'/'+QString::number(size);
    const auto cache=QString::fromUtf8(QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256).toHex())+".webp";
    const auto ext=QFileInfo(path).suffix().toLower();const QString kind=mediaKind(ext);
    const auto metadata=inspectMedia(path,QDir(catalog.dataDirectory).filePath("thumbs/"+cache),kind);
    const auto palette=metadata.value("palette").toArray();const QColor color(palette.isEmpty()?QString():palette.first().toString());
    catalog.transaction([&]{
        const bool fresh=catalog.query("SELECT id FROM assets WHERE root_id=? AND rel_path=?",{root,rel}).isEmpty();
        const auto inserted=catalog.execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,size,mtime_ns,added,width,height,palette,red,green,blue,thumb,identity,source) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(root_id,rel_path) DO UPDATE SET source=excluded.source",{root,rel,QFileInfo(path).fileName(),ext,kind,size,mtime,QDateTime::currentMSecsSinceEpoch()/1000.0,metadata.value("width"),metadata.value("height"),QString::fromUtf8(QJsonDocument(palette).toJson(QJsonDocument::Compact)),color.isValid()?color.red():-1,color.isValid()?color.green():-1,color.isValid()?color.blue():-1,metadata.value("thumb"),identityFor(path),source});
        if(fresh) Detail::prependImportedAsset([&](const QString& sql,const QJsonArray& args){catalog.execute(sql,args);},root,inserted.value("lastrowid").toInteger(),rel);
    });
}
}
QStringList ClipboardImages::links(const QMimeData& mime) {
    QStringList values;for(const auto& url:mime.urls()) if(url.scheme().compare("http",Qt::CaseInsensitive)==0||url.scheme().compare("https",Qt::CaseInsensitive)==0) values.append(url.toString());
    if(mime.hasHtml()) {QTextDocument document;document.setHtml(mime.html());for(auto block=document.begin();block.isValid();block=block.next()) for(auto it=block.begin();!it.atEnd();++it) {auto fragment=it.fragment();if(fragment.isValid()&&fragment.charFormat().isImageFormat()) {QTextDocument decoded;auto name=fragment.charFormat().toImageFormat().name();name.replace("<","&lt;").replace(">","&gt;");decoded.setHtml("<span>"+name+"</span>");values.append(decoded.toPlainText());}}}
    if(mime.hasText()) {auto text=mime.text();text.replace(QRegularExpression("[,;](?=https?://)",QRegularExpression::CaseInsensitiveOption),"\n");auto matches=QRegularExpression(QStringLiteral("https?://[^\\s<>\"'　，；]+"),QRegularExpression::CaseInsensitiveOption).globalMatch(text);while(matches.hasNext()) {auto value=matches.next().captured();while(!value.isEmpty()&&QStringLiteral(".,;。；，)]}）】").contains(value.back())) value.chop(1);values.append(value);}}
    QStringList result;for(const auto& value:values) {const QUrl url(value);if(url.isValid()&&!url.host().isEmpty()&&(url.scheme().compare("http",Qt::CaseInsensitive)==0||url.scheme().compare("https",Qt::CaseInsensitive)==0)&&!result.contains(value)) result.append(value);}return result;
}
QJsonObject ClipboardImages::indexExisting(Catalog& catalog,const QString& path,const QString& base,qint64 root,const QString& source,const QString& note,const QString& logical) {
    if(mediaKind(QFileInfo(path).suffix()).isEmpty()) throw Error(I18n::text("error.image_files_only"));
    if(catalog.managed(root)) {const auto row=catalog.ownFile(root,path,logical.isEmpty()?QDir(base).relativeFilePath(path):logical,source,note);if(within(path,base)&&!within(path,base+"/images")) QFile::remove(path);return row;}if(!QFileInfo(path).isFile()||!within(path,base)) throw Error(Foldera::I18n::text("ui.2f1a851fcbf4"));indexImage(catalog,path,base,root,source);catalog.execute("UPDATE assets SET note=? WHERE root_id=? AND rel_path=?",{note,root,QDir(base).relativeFilePath(path)});catalog.commit();const auto rows=catalog.query("SELECT id FROM assets WHERE root_id=? AND rel_path=?",{root,QDir(base).relativeFilePath(path)});return rows.isEmpty()?QJsonObject():catalog.asset(rows.first().value("id").toInteger());}
QJsonObject ClipboardImages::importImages(Catalog& catalog,const QList<ClipboardImage>& items,const QString& target,qint64 root,const FileTask& task) {
    QString base;for(const auto& r:catalog.roots(true)) if(r.value("id").toInteger()==root) base=r.value("path").toString();if(base.isEmpty()) throw Error(Foldera::I18n::text("ui.e571968d4d9c"));
    if(catalog.managed(root)) {
        if(!within(target,base)) throw Error(Foldera::I18n::text("error.invalid_target"));
        auto folder=QDir(base).relativeFilePath(target);if(folder==".") folder.clear();
        if(!folder.isEmpty()&&!catalog.folderPaths(root).contains(folder)) throw Error(Foldera::I18n::text("ui.58806ebe0251"));
        QJsonArray files,errors;auto result=[&]{return QJsonObject{{"owned",true},{"count",files.size()},{"files",files},{"directories",QJsonArray()},{"errors",errors},{"root_id",root},{"target",target}};};
        try {for(const auto& item:items) {
            task.check();QByteArray content;QString ext;
            try {
                if(!item.image.isNull()) {QBuffer buffer(&content);buffer.open(QIODevice::WriteOnly);if(!item.image.save(&buffer,"PNG")) throw Error(Foldera::I18n::text("error.cannot_save_clipboard_image"));ext="png";}
                else {content=download(item.url,task);ext=extensionFor(content);}
                QTemporaryDir temp;const auto temporary=temp.filePath("image."+ext);QFile output(temporary);
                if(!output.open(QIODevice::WriteOnly)||output.write(content)!=content.size()) throw Error(Foldera::I18n::text("error.cannot_write_clipboard_image"));output.close();
                auto name=imageName(item)+'.'+ext;const auto original=name;int n=2;
                auto logical=[&]{return (folder.isEmpty()?QString():folder+'/')+name;};
                while(!catalog.query("SELECT 1 FROM assets WHERE root_id=? AND rel_path=?",{root,logical()}).isEmpty()) name=QFileInfo(original).completeBaseName()+QString(" (%1).").arg(n++)+ext;
                const auto row=catalog.ownFile(root,temporary,logical(),item.url);
                files.append(QJsonObject{{"id",row.value("id")},{"path",catalog.pathFor(row)},{"size",row.value("size")},{"mtime_ns",row.value("mtime_ns")}});
            }catch(const std::exception& e) {task.check();errors.append(QJsonObject{{"url",item.url},{"error",QString::fromUtf8(e.what())}});}
        }task.check();}catch(...) {FileOperations(catalog).undoImport(result());throw;}return result();
    }
auto checkTarget=[&]{if(!QFileInfo(target).isDir()||!within(target,base)) throw Error(Foldera::I18n::text("ui.292a9be1f397"));};checkTarget();QJsonArray files,errors;
    auto result=[&]{return QJsonObject{{"count",files.size()},{"files",files},{"directories",QJsonArray()},{"errors",errors},{"root_id",root},{"target",QDir::toNativeSeparators(target)}};};
    try {int number=0;for(const auto& item:items) {task.check();task.progress(Foldera::I18n::text("ui.2e1a468dc513").arg(++number).arg(items.size()));QString saved,temporary;
        try {QByteArray content;QString ext;if(!item.image.isNull()) {QBuffer buffer(&content);buffer.open(QIODevice::WriteOnly);if(!item.image.save(&buffer,"PNG")) throw Error(Foldera::I18n::text("ui.7d436df3c942"));ext="png";}else {content=download(item.url,task);ext=extensionFor(content);}task.check();checkTarget();const auto stem=imageName(item);
            temporary=QDir(target).filePath(".foldera-paste-"+QUuid::createUuid().toString(QUuid::Id128)+".tmp");QFile output(temporary);if(!output.open(QIODevice::WriteOnly|QIODevice::NewOnly)) throw Error(output.errorString());if(output.write(content)!=content.size()||!output.flush()) throw Error(output.errorString());output.close();
            for(int suffix=1;suffix<10000;++suffix) {const auto path=QDir(target).filePath(stem+(suffix==1?QString():QString(" (%1)").arg(suffix))+'.'+ext);if(QFile::rename(temporary,path)) {saved=path;break;}if(!QFileInfo::exists(path)) throw Error(Foldera::I18n::text("ui.c5e3e06c7d2d")+path);}
            if(saved.isEmpty()) throw Error(Foldera::I18n::text("ui.7474b7364e5a"));const QJsonObject entry{{"path",QDir::toNativeSeparators(saved)},{"size",QFileInfo(saved).size()},{"mtime_ns",modifiedNs(saved)}};indexImage(catalog,saved,base,root,item.url);files.append(entry);
            QFile::remove(temporary);
        }catch(const std::exception& e) {if(!temporary.isEmpty()) QFile::remove(temporary);if(!saved.isEmpty()) QFile::remove(saved);task.check();errors.append(QJsonObject{{"url",item.url},{"error",QString::fromUtf8(e.what())}});}
    }task.check();}catch(...) {FileOperations(catalog).undoImport(result());throw;}return result();
}
}
