#include "ui_language.h"
#include "file_operations.h"
#include "image_algorithms.h"
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QLockFile>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryFile>
#include <QtCore/QUuid>
#include <QtGui/QImageReader>
#include <QtGui/QImageWriter>
#include <QtGui/QTransform>
namespace Foldera {
namespace {
QString digest(const QString& path) {
    QFile file(path);QCryptographicHash hash(QCryptographicHash::Sha256);
    if(!file.open(QIODevice::ReadOnly)||!hash.addData(&file)) throw Error(Foldera::I18n::text("ui.878f9af54ea7")+path);
    return QString::fromLatin1(hash.result().toHex());
}
void copyBytes(QIODevice& source,QIODevice& destination,const FileTask& task) {
    while(!source.atEnd()) {
        task.check();const auto bytes=source.read(1024*1024);
        if(bytes.isEmpty()||destination.write(bytes)!=bytes.size()) throw Error(Foldera::I18n::text("ui.b82a2ce5d9b1"));
    }
}
void saveState(const QString& path,const QJsonObject& state) {
    QSaveFile file(path);file.setDirectWriteFallback(false);const auto data=QJsonDocument(state).toJson(QJsonDocument::Compact);
    if(!file.open(QIODevice::WriteOnly)||file.write(data)!=data.size()||!file.commit()) throw Error(Foldera::I18n::text("ui.b0b604757b8c")+file.errorString());
}
QJsonArray matrix(const QTransform& value) {return {qRound(value.m11()),qRound(value.m12()),qRound(value.m21()),qRound(value.m22())};}
QTransform transform(const QJsonValue& value) {
    const auto entries=value.toArray();if(entries.size()!=4) throw Error(Foldera::I18n::text("ui.7285eed84eb4"));
    int n[4];for(int i=0;i<4;++i) {n[i]=entries[i].toInt(9);if(n[i]<-1||n[i]>1) throw Error(Foldera::I18n::text("error.invalid_image_transform"));}
    if(n[0]*n[0]+n[1]*n[1]!=1||n[2]*n[2]+n[3]*n[3]!=1||n[0]*n[2]+n[1]*n[3]!=0) throw Error(Foldera::I18n::text("error.invalid_image_transform"));
    return QTransform(n[0],n[1],n[2],n[3],0,0);
}
}
bool FileOperations::canTransformImage(const QJsonObject& row) {
    const auto ext=row.value("ext").toString().toLower().toLatin1();
    return row.value("kind")=="image"&&QImageWriter::supportedImageFormats().contains(ext)&&ext!="gif"&&ext!="ico"&&!row.value("missing").toBool();
}
QJsonObject FileOperations::transformImage(qint64 id,int operation,const FileTask& task) {
    if(operation<0||operation>3) throw Error(Foldera::I18n::text("error.invalid_image_operation"));
    const auto row=catalog.asset(id);if(row.isEmpty()||!canTransformImage(row)) throw Error(Foldera::I18n::text("ui.27f2554fd7ec"));
    const auto path=catalog.pathFor(row),uid=row.value("uid").toString();
    const auto base=imageBackupDirectory(row);
    if(!uid.isEmpty()&&(uid.size()!=32||uid.contains('/')||uid.contains('\\')||uid.contains(".."))) throw Error(Foldera::I18n::text("error.invalid_original_backup_uid"));
    if(!QDir().mkpath(base)) throw Error(Foldera::I18n::text("ui.2715f10a7e98"));
    QLockFile lock(base+"/edit.lock");if(!lock.tryLock(30000)) throw Error(Foldera::I18n::text("ui.864ad79297f9"));
    const auto before=digest(path);
    const auto backup=base+"/original."+QFileInfo(path).suffix(),record=base+"/state.json";
    if(!QFileInfo::exists(backup)) {
        QImageReader probe(path);const auto format=probe.format();const auto count=probe.imageCount();
        if(!QImageWriter::supportedImageFormats().contains(format)||count>1||(probe.supportsAnimation()&&count!=1)) throw Error(Foldera::I18n::text("ui.93e5cdf88e6c"));
        QFile original(path);QSaveFile out(backup);out.setDirectWriteFallback(false);
        if(!original.open(QIODevice::ReadOnly)||!out.open(QIODevice::WriteOnly)) throw Error(Foldera::I18n::text("ui.bb77263ec2ac"));
        copyBytes(original,out,task);if(!out.commit()) throw Error(Foldera::I18n::text("ui.38bde5702a74"));
    }
    const auto masterHash=digest(backup);
    QJsonObject state;
    if(QFileInfo::exists(record)) {
        QFile file(record);QJsonParseError error;if(!file.open(QIODevice::ReadOnly)) throw Error(Foldera::I18n::text("ui.1efe4cc3d828"));
        state=QJsonDocument::fromJson(file.readAll(),&error).object();
        if(error.error!=QJsonParseError::NoError||state.value("version")!=1||state.value("original_sha256")!=masterHash) throw Error(Foldera::I18n::text("ui.b9013d611c33"));
    } else {
        if(masterHash!=before) throw Error(Foldera::I18n::text("ui.0f753d7ff2ca"));
        state={{"version",1},{"original_sha256",masterHash},{"result_sha256",before},{"matrix",matrix(QTransform())}};saveState(record,state);
    }
    // Recover the two-file save boundary before accepting another edit.
    if(state.contains("pending")) {
        const auto pending=state.value("pending").toObject();transform(pending.value("matrix"));
        if(before==pending.value("result_sha256").toString()) {state["matrix"]=pending.value("matrix");state["result_sha256"]=pending.value("result_sha256");}
        else if(before!=state.value("result_sha256").toString()) throw Error(Foldera::I18n::text("ui.703fb1655314"));
        state.remove("pending");saveState(record,state);
    }
    if(before!=state.value("result_sha256").toString()) throw Error(Foldera::I18n::text("ui.ec510af61885"));
    const auto previous=transform(state.value("matrix"));
    const QTransform step=operation==0?QTransform(0,1,-1,0,0,0):operation==3?QTransform(0,-1,1,0,0,0):operation==1?QTransform(1,0,0,-1,0,0):QTransform(-1,0,0,1,0,0);
    const auto next=previous*step;
    QImageReader reader(backup);reader.setAutoTransform(true);const auto format=reader.format();
    const auto source=reader.read();if(source.isNull()) throw Error(Foldera::I18n::text("ui.a68064b114a6")+reader.errorString());
    task.check();QImage result;
    // Use Qt's exact quarter-turn and mirror paths: the generic affine path
    // can discard RGB values in fully transparent pixels.
    const QTransform vertical(1,0,0,-1,0,0);
    for(int angle=0;angle<360;angle+=90) {
        const auto rotation=QTransform().rotate(angle);
        if(next==rotation) {result=angle?source.transformed(rotation,Qt::FastTransformation):source;break;}
        if(next==rotation*vertical) {const auto turned=angle?source.transformed(rotation,Qt::FastTransformation):source;result=turned.flipped(Qt::Vertical);break;}
    }
    if(result.isNull()) throw Error(Foldera::I18n::text("error.invalid_cumulative_image_transform"));
    QTemporaryFile staged(QDir(QFileInfo(path).absolutePath()).filePath(".foldera-image-XXXXXX.tmp"));
    if(!staged.open()) throw Error(Foldera::I18n::text("ui.b566efc2c587")+staged.errorString());
    if(next.isIdentity()) {QFile original(backup);if(!original.open(QIODevice::ReadOnly)) throw Error(original.errorString());copyBytes(original,staged,task);}
    else {QImageWriter writer(&staged,format);writer.setQuality(100);writer.setOptimizedWrite(true);if(!writer.write(result)) throw Error(Foldera::I18n::text("ui.8e836a23628b")+writer.errorString());}
    if(!staged.flush()) throw Error(staged.errorString());const auto resultHash=digest(staged.fileName());
    const auto thumbName="edit-"+QUuid::createUuid().toString(QUuid::Id128)+".webp",thumbPath=QDir(catalog.dataDirectory).filePath("thumbs/"+thumbName);
    const auto thumb=thumbnailImage(result,720);const auto palette=imagePalette(thumb);QSaveFile thumbFile(thumbPath);
    if(!thumbFile.open(QIODevice::WriteOnly)||!thumb.save(&thumbFile,"WEBP",90)||!thumbFile.commit()) throw Error(Foldera::I18n::text("ui.3799c5a44066"));
    task.check();if(digest(path)!=before) {QFile::remove(thumbPath);throw Error(Foldera::I18n::text("ui.b24352248e24"));}
    QTemporaryFile previousBytes(QDir(QFileInfo(path).absolutePath()).filePath(".foldera-before-XXXXXX.tmp"));
    if(!previousBytes.open())throw Error(Foldera::I18n::text("ui.6ea4c14713b6"));
    {QFile input(path);if(!input.open(QIODevice::ReadOnly))throw Error(input.errorString());copyBytes(input,previousBytes,task);if(!previousBytes.flush())throw Error(previousBytes.errorString());}
    state["pending"]=QJsonObject{{"matrix",matrix(next)},{"result_sha256",resultHash}};saveState(record,state);
    bool replaced=false;
    try {
        catalog.transaction([&] {
            QSaveFile output(path);output.setDirectWriteFallback(false);if(!output.open(QIODevice::WriteOnly)) throw Error(Foldera::I18n::text("ui.a562b52e11cc")+output.errorString());
            if(!staged.seek(0)) throw Error(staged.errorString());copyBytes(staged,output,task);task.check();
            if(!output.commit()) throw Error(Foldera::I18n::text("ui.404470fe045a")+output.errorString());replaced=true;
            const QColor color(palette.isEmpty()?QString():palette.first().toString());
            catalog.execute("UPDATE assets SET width=?,height=?,size=?,mtime_ns=?,fingerprint=?,thumb=?,palette=?,red=?,green=?,blue=?,missing=0 WHERE id=?",
                {result.width(),result.height(),QFileInfo(path).size(),modifiedNs(path),resultHash,thumbName,QString::fromUtf8(QJsonDocument(palette).toJson(QJsonDocument::Compact)),color.isValid()?color.red():-1,color.isValid()?color.green():-1,color.isValid()?color.blue():-1,id});
        });
    } catch(...) {
        if(replaced) {
            QSaveFile restore(path);restore.setDirectWriteFallback(false);FileTask recovery;
            if(!previousBytes.seek(0)||!restore.open(QIODevice::WriteOnly)) {previousBytes.setAutoRemove(false);throw Error(Foldera::I18n::text("ui.06d6a249730e")+previousBytes.fileName());}
            try {copyBytes(previousBytes,restore,recovery);if(!restore.commit())throw Error(restore.errorString());}catch(...) {previousBytes.setAutoRemove(false);throw Error(Foldera::I18n::text("ui.606f14a63a56")+previousBytes.fileName());}
        }
        QFile::remove(thumbPath);throw;
    }
    state["matrix"]=matrix(next);state["result_sha256"]=resultHash;state.remove("pending");
    try {saveState(record,state);}catch(const std::exception& e){catalog.warn(Foldera::I18n::text("ui.85d9e7809e0c")+QString::fromUtf8(e.what()));}
    return {{"count",1},{"id",id},{"backup",backup},{"path",path},{"silent_completion",true}};
}
}
