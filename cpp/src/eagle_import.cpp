#include "ui_language.h"
#include "file_operations.h"
#include "media_metadata.h"
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QSaveFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonParseError>
#include <QtCore/QUuid>
#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtGui/QColor>
namespace Foldera {
namespace {
QJsonObject eagleJson(const QString& path) {
    QFile file(path);if(!file.open(QIODevice::ReadOnly)) throw Error(Foldera::I18n::text("ui.7bd50d3e29b3")+path);
    QJsonParseError error;const auto doc=QJsonDocument::fromJson(file.readAll(),&error);
    if(error.error!=QJsonParseError::NoError||!doc.isObject()) throw Error(Foldera::I18n::text("ui.688433ce2534")+path);return doc.object();
}
void eagleWrite(const QString& path,const QJsonObject& data) {
    QSaveFile file(path);const auto bytes=QJsonDocument(data).toJson(QJsonDocument::Compact);
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit()) throw Error(Foldera::I18n::text("ui.0f5637409bd6"));
}
QString eagleName(QString name) {
    for(auto& ch:name) if(ch.unicode()<32||QStringLiteral("<>:\"/\\|?*").contains(ch)) ch='_';
    name=name.trimmed();while(name.endsWith('.')||name.endsWith(' ')) name.chop(1);if(name.isEmpty()) name=Foldera::I18n::text("ui.67bee6acfc3c");return name;
}
void eagleCopy(const QString& from,const QString& to,const FileTask& task) {
    QFile input(from),output(to);if(!input.open(QIODevice::ReadOnly)||!output.open(QIODevice::WriteOnly|QIODevice::NewOnly)) throw Error(Foldera::I18n::text("ui.3396caa5c45c")+from);
    while(!input.atEnd()) {task.check();const auto bytes=input.read(1024*1024);if(bytes.isEmpty()&&input.error()!=QFile::NoError) throw Error(Foldera::I18n::text("ui.efd7d97feb8b")+from);if(output.write(bytes)!=bytes.size()) throw Error(Foldera::I18n::text("ui.318578b04e87"));}
    if(!output.flush()) throw Error(Foldera::I18n::text("ui.7f238bfd1d0e"));
}
}
QJsonObject FileOperations::convertEagle(const QString& source,const QString& destination,const FileTask& task) {
    if(!QFileInfo(source).isDir()) throw Error(Foldera::I18n::text("ui.cb3d1a2e95b4"));
    const auto base=QFileInfo(source).canonicalFilePath();const auto target=QDir::cleanPath(QFileInfo(destination).absoluteFilePath());
    if(within(target,base)||within(base,target)) throw Error(Foldera::I18n::text("ui.5792c18ab5ab"));
    const auto manifest=eagleJson(base+"/metadata.json");if(!manifest.value("folders").isArray()||!QFileInfo(base+"/images").isDir()) throw Error(Foldera::I18n::text("ui.6ca3b561f5d5"));
    auto emptyTarget=[&] {return !QFileInfo::exists(target)||(QFileInfo(target).isDir()&&!QFileInfo(target).isSymLink()&&QDir(target).entryList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System).isEmpty());};
    if(!emptyTarget()) throw Error(Foldera::I18n::text("ui.9499d613876d"));
    const auto stage=QFileInfo(target).absolutePath()+"/.ripo-eagle-"+QUuid::createUuid().toString(QUuid::Id128);
    if(!QDir().mkdir(stage)) throw Error(Foldera::I18n::text("ui.cd29a657467a"));
    try {
        if(!QDir().mkpath(stage+"/images")||!QDir().mkpath(stage+"/metadata")) throw Error(Foldera::I18n::text("ui.cd29a657467a"));
        QJsonArray folders,colors,orders;QHash<QString,QString> folderPaths;QSet<QString> usedFolders;
        std::function<void(const QJsonArray&,const QString&)> addFolders=[&](const QJsonArray& list,const QString& parent) {
            int position=0;for(const auto& value:list) {task.check();const auto folder=value.toObject();const auto id=folder.value("id").toString();if(id.isEmpty()||folderPaths.contains(id)) throw Error(Foldera::I18n::text("ui.193baeef2bef"));
                const auto name=eagleName(folder.value("name").toString());const auto requested=(parent.isEmpty()?QString():parent+'/')+name;auto path=requested;int suffix=2;while(usedFolders.contains(path.toCaseFolded())) path=requested+QString(" (%1)").arg(suffix++);usedFolders.insert(path.toCaseFolded());folderPaths[id]=path;folders.append(QJsonObject{{"rel_path",path}});orders.append(QJsonObject{{"rel_path",path},{"position",position++}});
                const QColor color(folder.value("iconColor").toString());if(color.isValid()) colors.append(QJsonObject{{"rel_path",path},{"color",color.name()}});addFolders(folder.value("children").toArray(),path);
            }
        };addFolders(manifest.value("folders").toArray(),{});
        QElapsedTimer feedback;feedback.start();int count=0,originals=0;QSet<QString> usedPaths;QDirIterator items(base+"/images",{"*.info"},QDir::Dirs|QDir::NoDotAndDotDot);
        while(items.hasNext()) {
            task.check();const auto itemDir=items.next();if(QFileInfo(itemDir).isSymLink()) throw Error(Foldera::I18n::text("ui.abeb128b9dd1"));const auto item=eagleJson(itemDir+"/metadata.json");const auto rawName=item.value("name").toString(),ext=item.value("ext").toString().toLower();
            if(rawName.isEmpty()||ext.contains('/')||ext.contains('\\')||ext.contains('.')) throw Error(Foldera::I18n::text("ui.ed6babf1f6db")+itemDir);
            if(mediaKind(ext).isEmpty()) continue;
            auto original=itemDir+'/'+rawName+(ext.isEmpty()?QString():'.'+ext);
            if(rawName.contains('/')||rawName.contains('\\')||!QFileInfo(original).isFile()) {QStringList candidates;for(const auto& info:QDir(itemDir).entryInfoList(QDir::Files)) if(info.fileName()!="metadata.json"&&!info.completeBaseName().endsWith("_thumbnail")&&info.suffix().compare(ext,Qt::CaseInsensitive)==0) candidates<<info.absoluteFilePath();if(candidates.size()!=1) throw Error(Foldera::I18n::text("ui.757295af82da")+rawName);original=candidates.first();}
            if(QFileInfo(original).isSymLink()||!within(original,base)) throw Error(Foldera::I18n::text("ui.fbf651be9098")+rawName);
            QStringList destinations;for(const auto& value:item.value("folders").toArray()) {if(!folderPaths.contains(value.toString())) throw Error(Foldera::I18n::text("ui.102ccdfa9247")+rawName);const auto path=folderPaths.value(value.toString());if(!destinations.contains(path)) destinations<<path;}if(destinations.isEmpty()) destinations<<QString();
            for(const auto& folder:destinations) {
                task.check();if(count==0||feedback.elapsed()>=100) {task.progress(Foldera::I18n::text("ui.0a4bd372a5f9").arg(count).arg(rawName));feedback.restart();}
                const auto uid=QUuid::createUuid().toString(QUuid::Id128),storage="images/"+uid+(ext.isEmpty()?QString():'.'+ext);eagleCopy(original,stage+'/'+storage,task);
                const auto name=eagleName(rawName)+(ext.isEmpty()?QString():'.'+ext),requested=(folder.isEmpty()?QString():folder+'/')+name;auto relative=requested;int suffix=2;while(usedPaths.contains(relative.toCaseFolded())) relative=(folder.isEmpty()?QString():folder+'/')+eagleName(rawName)+QString(" (%1)").arg(suffix++)+(ext.isEmpty()?QString():'.'+ext);usedPaths.insert(relative.toCaseFolded());
                QJsonArray palette;for(const auto& p:item.value("palettes").toArray()) {const auto rgb=p.toObject().value("color").toArray();if(rgb.size()==3) palette.append(QColor(rgb[0].toInt(),rgb[1].toInt(),rgb[2].toInt()).name());}
                const QColor dominant(palette.isEmpty()?QString():palette.first().toString());const auto now=QDateTime::currentMSecsSinceEpoch();
                QJsonObject row{{"uid",uid},{"storage_path",storage},{"rel_path",relative},{"name",QFileInfo(relative).fileName()},{"ext",ext},{"kind",mediaKind(ext)},{"size",QFileInfo(original).size()},{"mtime_ns",modifiedNs(stage+'/'+storage)},{"added",item.value("btime").toDouble(now)/1000.0},{"width",item.value("width").toInt()},{"height",item.value("height").toInt()},{"red",dominant.isValid()?dominant.red():-1},{"green",dominant.isValid()?dominant.green():-1},{"blue",dominant.isValid()?dominant.blue():-1},{"palette",palette},{"thumb",""},{"fingerprint",""},{"rating",qBound(0,item.value("star").toInt(),5)},{"favorite",0},{"note",item.value("annotation").toString()},{"source",item.value("url").toString()},{"hidden",int(item.value("isDeleted").toBool())},{"missing",0},{"tags",item.value("tags").toArray()}};
                eagleWrite(stage+"/metadata/"+uid+".json",row);++count;
            }++originals;
        }
        task.check();eagleWrite(stage+"/library.json",{{"format","foldera-owned"},{"version",1},{"id",QUuid::createUuid().toString(QUuid::Id128)},{"name",QFileInfo(target).fileName()},{"folders",folders},{"folder_settings",colors},{"folder_order",orders},{"asset_order",QJsonArray()},{"collections",QJsonArray()}});
        if(!emptyTarget()) throw Error(Foldera::I18n::text("ui.50d1f668716f"));
        const bool existed=QFileInfo::exists(target);if(existed&&!QDir().rmdir(target)) throw Error(Foldera::I18n::text("ui.84616fc2dd70"));
        if(!QDir().rename(stage,target)) {if(existed) QDir().mkpath(target);throw Error(Foldera::I18n::text("ui.25374630c1b3"));}
        return {{"path",target},{"count",count},{"originals",originals},{"silent_completion",true}};
    }catch(...) {QDir(stage).removeRecursively();throw;}
}
}
