#include "ui_language.h"
#include "native.h"
#include "library_location.h"
#include "media_metadata.h"
#include "import_order.h"
#include <QtCore/QJsonDocument>
#include <QtGui/QImageReader>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QThread>
#include <QtCore/QUuid>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>
#include <QtSql/QSqlError>
#include <QtSql/QSqlRecord>
#include <cstdlib>
#include <cstring>

namespace {
void* response(const QJsonObject& object) {
    const auto data=QJsonDocument(object).toJson(QJsonDocument::Compact);auto* result=std::malloc(size_t(data.size())+1);
    if(result) {std::memcpy(result,data.constData(),size_t(data.size()));static_cast<char*>(result)[data.size()]='\0';}return result;
}
class Connection {
public:
    QString name=QUuid::createUuid().toString();QSqlDatabase db;
    explicit Connection(const QString& path):db(QSqlDatabase::addDatabase("QSQLITE",name)) {db.setDatabaseName(path);db.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=200");}
    ~Connection() {db.close();db=QSqlDatabase();QSqlDatabase::removeDatabase(name);}
};
}
extern "C" void* foldera_query(const char* database,const char* sql,const char* arguments) {
    // A connection belongs exclusively to its calling thread; no shared SQLite handle.
    Connection connection(QString::fromUtf8(database));
    if(!connection.db.open()) return response({{"ok",false},{"error",connection.db.lastError().text()}});
    QJsonParseError error;const auto parameters=QJsonDocument::fromJson(arguments,&error);
    if(error.error!=QJsonParseError::NoError || !parameters.isArray()) return response({{"ok",false},{"error","Invalid query arguments"}});
    QSqlQuery query(connection.db);query.setForwardOnly(true);
    if(!query.prepare(QString::fromUtf8(sql))) return response({{"ok",false},{"error",query.lastError().text()}});
    for(const auto& value:parameters.array()) query.addBindValue(value.isNull()?QVariant(QMetaType::fromType<QString>()):value.toVariant());
    if(!query.exec()) return response({{"ok",false},{"error",query.lastError().text()}});
    QJsonArray rows;const auto record=query.record();
    while(query.next()) {QJsonObject row;for(int i=0;i<record.count();++i) row[record.fieldName(i)]=QJsonValue::fromVariant(query.value(i));rows.append(row);}
    return response({{"ok",true},{"rows",rows}});
}


#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtCore/QDir>
#include <QtCore/QRegularExpression>
#include <QtCore/QFile>

namespace {
class Database {
public:
    QString name=QUuid::createUuid().toString(),path;
    QSqlDatabase db;
    Qt::HANDLE thread=QThread::currentThreadId();
    bool transaction=false;
    explicit Database(const QString& file,int timeout):path(file),db(QSqlDatabase::addDatabase("QSQLITE",name)) {
        db.setDatabaseName(path);db.setConnectOptions("QSQLITE_BUSY_TIMEOUT="+QString::number(timeout));db.open();
    }
    ~Database() {db.close();db=QSqlDatabase();QSqlDatabase::removeDatabase(name);}
    QJsonObject failure(const QSqlError& error) const {
        const auto native=error.nativeErrorCode();const auto type=(native.section(',',0,0).toInt()&255)==19?"IntegrityError":"OperationalError";
        return {{"ok",false},{"error",error.text()},{"type",type}};
    }
    QJsonObject run(const QString& sql,const QJsonArray& params) {
        if(sql.trimmed().isEmpty()) return {{"ok",true},{"columns",QJsonArray()},{"rows",QJsonArray()},{"rowcount",-1}};
        const auto token=sql.trimmed().section(QRegularExpression("\\s+"),0,0).toUpper();
        if(!transaction && (token=="INSERT"||token=="UPDATE"||token=="DELETE"||token=="REPLACE")) {
            if(!db.transaction()) return failure(db.lastError());transaction=true;
        }
        QSqlQuery query(db);query.setForwardOnly(true);
        if(!query.prepare(sql)) return failure(query.lastError());
        for(const auto& param:params) query.addBindValue(param.isNull()?QVariant(QMetaType::fromType<QString>()):param.toVariant());
        if(!query.exec()) return failure(query.lastError());
        QJsonArray columns,rows;const auto record=query.record();for(int i=0;i<record.count();++i) columns.append(record.fieldName(i));
        if(query.isSelect()) while(query.next()) {QJsonArray row;for(int i=0;i<record.count();++i) row.append(query.isNull(i)?QJsonValue(QJsonValue::Null):QJsonValue::fromVariant(query.value(i)));rows.append(row);}
        return {{"ok",true},{"columns",columns},{"rows",rows},{"rowcount",query.isSelect()?qint64(-1):query.numRowsAffected()},{"lastrowid",QJsonValue::fromVariant(query.lastInsertId())}};
    }
    QJsonObject commit(bool rollback=false) {
        if(!transaction) return {{"ok",true}};
        const bool success=rollback?db.rollback():db.commit();if(!success) return failure(db.lastError());transaction=false;return {{"ok",true}};
    }
    QJsonObject backup(const QString& destination) {
        if(QFileInfo(destination).absoluteFilePath().compare(QFileInfo(path).absoluteFilePath(),Qt::CaseInsensitive)==0) return {{"ok",false},{"error","Backup destination is the current catalog"}};
        const auto flushed=commit();if(!flushed.value("ok").toBool()) return flushed;
        const auto temporary=QFileInfo(destination).dir().filePath(".foldera-backup-"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".sqlite3");
        auto result=run("VACUUM main INTO ?",{temporary});
        if(!result.value("ok").toBool()) {QFile::remove(temporary);return result;}
        QFile source(temporary);QSaveFile output(destination);QString error;
        if(!source.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) error=source.isOpen()?output.errorString():source.errorString();
        else {
            while(!source.atEnd()) {const auto chunk=source.read(1024*1024);if(chunk.isEmpty()&&source.error()!=QFileDevice::NoError) {error=source.errorString();break;}if(output.write(chunk)!=chunk.size()) {error=output.errorString();break;}}
            if(error.isEmpty()&&!output.commit()) error=output.errorString();
        }
        source.close();QFile::remove(temporary);
        return error.isEmpty()?QJsonObject{{"ok",true}}:QJsonObject{{"ok",false},{"error",error}};
    }
    QJsonObject call(const QJsonObject& request) {
        if(thread!=QThread::currentThreadId()) return {{"ok",false},{"error","Database connection used from a different thread"},{"type","ProgrammingError"}};
        if(!db.isOpen()) return failure(db.lastError());
        const auto action=request.value("action").toString();
        if(action=="commit") return commit();
        if(action=="rollback") return commit(true);
        if(action=="backup") return backup(request.value("destination").toString());
        if(action=="transaction") return {{"ok",true},{"in_transaction",transaction}};
        const auto sql=request.value("sql").toString();
        if(action=="execute") return run(sql,request.value("parameters").toArray());
        if(action=="executemany") {
            QJsonObject result{{"ok",true},{"columns",QJsonArray()},{"rows",QJsonArray()},{"lastrowid",QJsonValue(QJsonValue::Null)}};qint64 count=0;
            for(const auto& values:request.value("parameters").toArray()) {result=run(sql,values.toArray());if(!result.value("ok").toBool()) return result;count+=result.value("rowcount").toInteger();}
            result["rowcount"]=count;return result;
        }
        if(action=="executescript") {
            auto result=commit();if(!result.value("ok").toBool()) return result;
            // This endpoint accepts the application's fixed schema (no triggers or
            // string literals containing semicolons), never arbitrary script input.
            for(const auto& statement:sql.split(';',Qt::SkipEmptyParts)) {result=run(statement,{});if(!result.value("ok").toBool()) return result;}
            return commit();
        }
        return {{"ok",false},{"error","Unsupported database action"},{"type","ProgrammingError"}};
    }
};
}
extern "C" {
void* foldera_database_open(const char* database,int timeoutMs) {return new Database(QString::fromUtf8(database),timeoutMs);}
void foldera_database_close(void* database) {delete static_cast<Database*>(database);}
void* foldera_database_call(void* database,const char* request) {
    QJsonParseError error;const auto document=QJsonDocument::fromJson(request,&error);
    if(error.error!=QJsonParseError::NoError || !document.isObject()) return response({{"ok",false},{"error","Invalid database request"}});
    return response(static_cast<Database*>(database)->call(document.object()));
}
}


#include <QtCore/QCryptographicHash>
#include <QtGui/QColor>
#include <QtCore/QElapsedTimer>
#include <QtCore/QDateTime>
#include <QtCore/QSet>
#include <QtCore/QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <atomic>
#include <deque>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
struct FileStat {qint64 size=0,modified=0;QString identity;};
FileStat fileStat(const QString& path) {
#ifdef Q_OS_WIN
    QString native=QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());if(!native.startsWith("\\\\?\\")) native=native.startsWith("\\\\")?"\\\\?\\UNC\\"+native.mid(2):"\\\\?\\"+native;
    const auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(handle==INVALID_HANDLE_VALUE) throw std::runtime_error((Foldera::I18n::text("ui.cc9bb908f001")+path).toStdString());
    BY_HANDLE_FILE_INFORMATION info{};
    const bool gotInfo=GetFileInformationByHandle(handle,&info);CloseHandle(handle);
    if(!gotInfo) throw std::runtime_error((Foldera::I18n::text("ui.f2aec2cd6eed")+path).toStdString());
    const auto modified=(quint64(info.ftLastWriteTime.dwHighDateTime)<<32)|info.ftLastWriteTime.dwLowDateTime;
    FileStat stat;stat.size=qint64((quint64(info.nFileSizeHigh)<<32)|info.nFileSizeLow);stat.modified=qint64(modified-116444736000000000ULL)*100;
    // Match the existing CPython 3.10 catalog identity exactly (32-bit volume + 64-bit file index).
    stat.identity=QString::number(info.dwVolumeSerialNumber)+":"+QString::number((quint64(info.nFileIndexHigh)<<32)|info.nFileIndexLow);return stat;
#else
    const QFileInfo info(path);if(!info.exists()) throw std::runtime_error(Foldera::I18n::text("error.file_unavailable").toStdString());return {info.size(),info.lastModified().toMSecsSinceEpoch()*1000000,{}};
#endif
}
QString kindFor(const QString& ext) {return Foldera::mediaKind(ext);}
QVector<QJsonObject> objectRows(const QJsonObject& result) {
    if(!result.value("ok").toBool()) throw std::runtime_error(result.value("error").toString().toStdString());
    const auto columns=result.value("columns").toArray();QVector<QJsonObject> rows;
    for(const auto& value:result.value("rows").toArray()) {const auto cells=value.toArray();QJsonObject row;for(int i=0;i<columns.size();++i) row[columns[i].toString()]=cells[i];rows.append(row);}return rows;
}
struct Scan {
    std::atomic_bool cancelled=false;
    int files=0,updated=0;
    QJsonArray errors,directories;
    FolderaScanEvent event=nullptr;FolderaMetadata metadata=nullptr;void* user=nullptr;
    void publish(int type,const QJsonObject& data={}) {if(event) {const auto encoded=QJsonDocument(data).toJson(QJsonDocument::Compact);event(type,encoded.constData(),user);}}
    void check(const QJsonObject& result) {if(!result.value("ok").toBool()) throw std::runtime_error(result.value("error").toString().toStdString());}
    QJsonObject inspect(const QString& source,const QString& destination,const QString& kind,bool lazy) {
        if(!metadata) return Foldera::inspectMedia(source,destination,kind,lazy);
        const auto s=source.toUtf8(),d=destination.toUtf8(),k=kind.toUtf8();const auto* value=static_cast<const char*>(metadata(s.constData(),d.constData(),k.constData(),lazy?1:0,user));
        if(!value) throw std::runtime_error(Foldera::I18n::text("error.image_metadata_unavailable").toStdString());const auto result=QJsonDocument::fromJson(value).object();if(result.contains("error")) throw std::runtime_error(result.value("error").toString().toStdString());return result;
    }
    void scanRoot(Database& database,const QJsonObject& root,const QString& data,bool lazy) {
        const QString base=root.value("path").toString();const auto rootId=root.value("id");
        auto query=[&](const QString& sql,const QJsonArray& params=QJsonArray()){auto result=database.run(sql,params);check(result);return result;};
        if(!QFileInfo(base).isDir()) {query("UPDATE assets SET missing=1 WHERE root_id=?",{rootId});check(database.commit());errors.append(Foldera::I18n::text("ui.a68e5efc1fee")+QDir::toNativeSeparators(base));return;}
        if(root.value("managed").toInt()) {
            for(const auto& row:objectRows(query("SELECT id,storage_path,size,mtime_ns,missing FROM assets WHERE root_id=?",{rootId}))) {
                if(cancelled) break;
                const auto path=QDir(base).filePath(row.value("storage_path").toString());++files;
                try {
                    const auto stat=fileStat(path);
                    if(stat.size!=row.value("size").toInteger()||stat.modified!=row.value("mtime_ns").toInteger()) {
                        QImageReader reader(path);const auto size=reader.size();
                        query("UPDATE assets SET size=?,mtime_ns=?,width=?,height=?,thumb='',fingerprint='',missing=0 WHERE id=?",
                              {stat.size,stat.modified,qMax(0,size.width()),qMax(0,size.height()),row.value("id")});++updated;
                    } else if(row.value("missing").toInt()) query("UPDATE assets SET missing=0 WHERE id=?",{row.value("id")});
                }catch(const std::exception&) {query("UPDATE assets SET missing=1 WHERE id=?",{row.value("id")});}
            }
            check(database.commit());publish(2);return;
        }
        if(Foldera::LibraryLocation::boundary(base)) throw std::runtime_error(Foldera::I18n::text("library.reopen_owned").toStdString());
        QMap<QString,QJsonObject> previous,identities;
        for(const auto& row:objectRows(query("SELECT * FROM assets WHERE root_id=?",{rootId}))) {previous[row.value("rel_path").toString()]=row;if(!row.value("identity").toString().isEmpty()) identities[row.value("identity").toString()]=row;}
        QSet<QString> seen;QStringList seenDirs;QJsonArray walkErrors;QElapsedTimer lastPublish;lastPublish.start();
        QThreadPool pool;pool.setMaxThreadCount(2);
        struct Pending {QString path,rel,kind,ext;FileStat stat;QFuture<QJsonObject> metadata;};std::deque<Pending> pending;
        auto publishNext=[&]() {
            auto entry=pending.front();pending.pop_front();
            try {
                const auto info=entry.metadata.result();const auto palette=info.value("palette").toArray();QColor rgb;
                if(!palette.isEmpty()) rgb=QColor(palette[0].toString());
                const QJsonArray values={rootId,entry.rel,QFileInfo(entry.path).fileName(),entry.ext,entry.kind,entry.stat.size,entry.stat.modified,QDateTime::currentMSecsSinceEpoch()/1000.0,info.value("width"),info.value("height"),QString::fromUtf8(QJsonDocument(palette).toJson(QJsonDocument::Compact)),rgb.isValid()?rgb.red():-1,rgb.isValid()?rgb.green():-1,rgb.isValid()?rgb.blue():-1,info.value("thumb"),entry.stat.identity};
                const bool fresh=objectRows(query("SELECT id FROM assets WHERE root_id=? AND rel_path=?",{rootId,entry.rel})).isEmpty();
                query("INSERT INTO assets(root_id,rel_path,name,ext,kind,size,mtime_ns,added,width,height,palette,red,green,blue,thumb,identity) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(root_id,rel_path) DO UPDATE SET name=excluded.name,ext=excluded.ext,kind=excluded.kind,size=excluded.size,mtime_ns=excluded.mtime_ns,width=excluded.width,height=excluded.height,palette=excluded.palette,red=excluded.red,green=excluded.green,blue=excluded.blue,thumb=excluded.thumb,identity=excluded.identity,missing=0,fingerprint=''",values);
                if(fresh) {
                    const auto id=objectRows(query("SELECT id FROM assets WHERE root_id=? AND rel_path=?",{rootId,entry.rel})).first().value("id").toInteger();
                    Foldera::Detail::prependImportedAsset([&](const QString& sql,const QJsonArray& args){query(sql,args);},rootId.toInteger(),id,entry.rel);
                }
                ++updated;if(updated==1 || lastPublish.elapsed()>=250) {check(database.commit());publish(2);lastPublish.restart();}
            } catch(const std::exception& exc) {errors.append(entry.path+": "+QString::fromUtf8(exc.what()));}
        };
        const QSet<QString> ignoredDirs={".git",".svn",".venv","venv","node_modules","__pycache__","$RECYCLE.BIN","System Volume Information",".foldera"};
        const QSet<QString> ignoredFiles={"desktop.ini","Thumbs.db",".DS_Store"};
        std::function<void(const QString&)> walk=[&](const QString& directory) {
            if(cancelled) return;
            if(directory!=base&&Foldera::LibraryLocation::boundary(directory)) {
                const auto rel=QDir(base).relativeFilePath(directory);
                query("DELETE FROM assets WHERE root_id=? AND uid='' AND (rel_path=? OR (rel_path>=? AND rel_path<?))",{rootId,rel,rel+'/',rel+'0'});
                return;
            }
            QDir dir(directory);if(!dir.isReadable()) {walkErrors.append(Foldera::I18n::text("ui.c88585ed26cc")+directory);return;}
            directories.append(QDir::toNativeSeparators(directory));const auto relative=QDir(base).relativeFilePath(directory);if(relative!=".") seenDirs.append(relative);
            const auto entries=dir.entryInfoList(QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System,QDir::NoSort);QStringList children;
            for(const auto& entry:entries) {
                if(cancelled) break;
                const auto filename=entry.fileName();if(entry.isSymLink()) continue;
                if(entry.isDir()) {if(!ignoredDirs.contains(filename)&&!filename.startsWith('.')&&entry.canonicalFilePath().compare(QFileInfo(data).canonicalFilePath(),Qt::CaseInsensitive)!=0) children.append(entry.absoluteFilePath());continue;}
                const auto lower=filename.toLower();if(ignoredFiles.contains(filename)||filename.startsWith('.')||filename.startsWith("~$")||lower.endsWith(".tmp")||lower.endsWith(".part")||lower.endsWith(".crdownload")) continue;
                const auto path=entry.absoluteFilePath(),rel=QDir(base).relativeFilePath(path);seen.insert(rel);++files;if(files%8==0) publish(1,{{"message",Foldera::I18n::text("ui.76c3274817e8")+filename},{"count",files}});
                try {
                    const auto stat=fileStat(path);auto old=previous.value(rel);const auto ext=entry.suffix().toLower(),kind=kindFor(ext);if(kind.isEmpty()) continue;
                    if(old.isEmpty()&&identities.contains(stat.identity)) {
                        const auto candidate=identities.value(stat.identity);const auto oldPath=QDir(base).filePath(candidate.value("rel_path").toString());
                        if(!QFileInfo::exists(oldPath)||QFileInfo(oldPath).canonicalFilePath().compare(entry.canonicalFilePath(),Qt::CaseInsensitive)==0) {old=candidate;seen.insert(old.value("rel_path").toString());query("UPDATE assets SET rel_path=?,name=?,ext=?,kind=?,missing=0 WHERE id=?",{rel,filename,ext,kind,old.value("id")});}
                    }
                    if(!old.isEmpty()&&old.value("mtime_ns").toInteger()==stat.modified&&old.value("size").toInteger()==stat.size&&(old.value("thumb").toString().isEmpty()||QFileInfo::exists(QDir(data).filePath("thumbs/"+old.value("thumb").toString())))) {if(old.value("missing").toInt()) query("UPDATE assets SET missing=0 WHERE id=?",{old.value("id")});continue;}
                    const auto key=QCryptographicHash::hash((QString::number(rootId.toInteger())+"/"+rel+"/"+QString::number(stat.modified)+"/"+QString::number(stat.size)).toUtf8(),QCryptographicHash::Sha256).toHex()+".webp";
                    const auto destination=QDir(data).filePath("thumbs/"+QString::fromUtf8(key));
                    auto future=QtConcurrent::run(&pool,[this,path,destination,kind,lazy](){return inspect(path,destination,kind,lazy);});
                    pending.push_back({path,rel,kind,ext,stat,future});if(updated==0||pending.size()>=4) publishNext();
                    while(!pending.empty()&&pending.front().metadata.isFinished()&&!cancelled) publishNext();
                } catch(const std::exception& exc) {errors.append(path+": "+QString::fromUtf8(exc.what()));}
            }
            while(!pending.empty()&&!cancelled) publishNext();check(database.commit());
            for(const auto& child:children) {if(cancelled) break;walk(child);}
        };
        walk(base);pool.waitForDone();
        if(!cancelled&&walkErrors.isEmpty()) {
            query("DELETE FROM folders WHERE root_id=?",{rootId});for(const auto& rel:seenDirs) query("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{rootId,rel});
            for(auto i=previous.begin();i!=previous.end();++i) if(!seen.contains(i.key())) query("UPDATE assets SET missing=1 WHERE id=? AND root_id=? AND rel_path=?",{i.value().value("id"),rootId,i.key()});
            query("UPDATE roots SET last_scan=? WHERE id=?",{QDateTime::currentMSecsSinceEpoch()/1000.0,rootId});
        }
        check(database.commit());for(const auto& error:walkErrors) errors.append(error);publish(2);
    }
    QJsonObject run(const QJsonObject& request) {
        const auto data=request.value("data").toString();const bool hash=request.value("hash").toBool();const auto rootIds=request.value("roots").toArray();
        try {
            Database database(QDir(data).filePath("catalog.sqlite3"),30000);if(!database.db.isOpen()) throw std::runtime_error(database.db.lastError().text().toStdString());
            check(database.run("PRAGMA foreign_keys=ON",{}));
            if(hash) {
                const auto sql="SELECT a.*,r.path AS root_path FROM assets a JOIN roots r ON r.id=a.root_id WHERE a.hidden=0"+QString(rootIds.isEmpty()?"":" AND a.root_id=?")+" ORDER BY a.added DESC,a.id DESC";
                const auto rows=objectRows(database.run(sql,rootIds.isEmpty()?QJsonArray():QJsonArray{rootIds[0]}));int count=0;
                for(const auto& row:rows) {
                    if(cancelled) break;publish(1,{{"message",Foldera::I18n::text("ui.906c19547550")+row.value("name").toString()},{"count",++count}});
                    if(row.value("missing").toInt()||!row.value("fingerprint").toString().isEmpty()) continue;
                    try {
                        const auto path=QDir(row.value("root_path").toString()).filePath(row.value("storage_path").toString().isEmpty()?row.value("rel_path").toString():row.value("storage_path").toString());const auto before=fileStat(path);QFile file(path);
                        if(!file.open(QIODevice::ReadOnly)) throw std::runtime_error(file.errorString().toStdString());QCryptographicHash digest(QCryptographicHash::Sha256);
                        while(!file.atEnd()&&!cancelled) {const auto block=file.read(1024*1024);if(block.isEmpty()&&file.error()!=QFileDevice::NoError) throw std::runtime_error(file.errorString().toStdString());digest.addData(block);}
                        const auto after=fileStat(path);
                        if(!cancelled&&before.modified==after.modified&&before.size==after.size) {check(database.run("UPDATE assets SET fingerprint=? WHERE id=?",{QString::fromUtf8(digest.result().toHex()),row.value("id")}));check(database.commit());++updated;}
                    } catch(const std::exception& exc) {errors.append(QString::fromUtf8(exc.what()));}++files;
                }
                publish(2);
            } else {
                const auto roots=objectRows(database.run("SELECT * FROM roots WHERE archived=0 ORDER BY name COLLATE NOCASE",{}));
                for(const auto& root:roots) {if(cancelled) break;if(!rootIds.isEmpty()&&!rootIds.contains(root.value("id"))) continue;scanRoot(database,root,data,request.value("lazy").toBool());}
            }
        } catch(const std::exception& exc) {errors.append(QString::fromUtf8(exc.what()));}
        return {{"files",files},{"updated",updated},{"errors",errors},{"directories",directories},{"cancelled",bool(cancelled)},{"hash",hash}};
    }
};
}
extern "C" {
void* foldera_scan_create() {return new Scan;}
void foldera_scan_cancel(void* scan) {static_cast<Scan*>(scan)->cancelled=true;}
void foldera_scan_destroy(void* scan) {delete static_cast<Scan*>(scan);}
void* foldera_scan_run(void* scan,const char* request,FolderaScanEvent event,FolderaMetadata metadata,void* user) {
    auto* worker=static_cast<Scan*>(scan);worker->event=event;worker->metadata=metadata;worker->user=user;
    return response(worker->run(QJsonDocument::fromJson(request).object()));
}
}
