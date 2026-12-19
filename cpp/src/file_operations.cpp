#include "ui_language.h"
#include "original_transfer.h"
#include "file_operations.h"
#include "move_order.h"
#include "media_metadata.h"
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>
#include <QtCore/QRegularExpression>
#include <QtCore/QLockFile>
#include <QtCore/QUuid>
#include <QtCore/QElapsedTimer>
#include <algorithm>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

namespace Foldera {
namespace {
QString token() {return QUuid::createUuid().toString(QUuid::Id128);}
void renamePath(const QString& source,const QString& target) {
    // QFile::rename can fall back to copying, which breaks rollback guarantees.
#ifdef Q_OS_WIN
    const auto s=QDir::toNativeSeparators(source),d=QDir::toNativeSeparators(target);
    if(!MoveFileExW(reinterpret_cast<LPCWSTR>(s.utf16()),reinterpret_cast<LPCWSTR>(d.utf16()),MOVEFILE_WRITE_THROUGH)) throw Error(Foldera::I18n::text("ui.f10ba0152ee0")+target+" ("+QString::number(GetLastError())+")");
#else
    if(QFileInfo::exists(target)||!QDir().rename(source,target)) throw Error(Foldera::I18n::text("error.cannot_move")+target);
#endif
}
QString uniqueName(const QString& original,int n) {const QFileInfo file(original);const auto suffix=file.suffix();return file.dir().filePath(file.completeBaseName().left(210)+QString(" (%1)").arg(n)+(suffix.isEmpty()?"":"."+suffix));}
bool underRelative(const QString& value,const QString& parent) {return value==parent||value.startsWith(parent+'/');}
void sameVolume(const QString& source,const QString& directory) {
#ifdef Q_OS_WIN
    wchar_t a[MAX_PATH]{},b[MAX_PATH]{};const auto s=QDir::toNativeSeparators(source),d=QDir::toNativeSeparators(directory);
    DWORD sourceVolume=0,targetVolume=0;
    if(!GetVolumePathNameW(reinterpret_cast<LPCWSTR>(s.utf16()),a,MAX_PATH)||!GetVolumePathNameW(reinterpret_cast<LPCWSTR>(d.utf16()),b,MAX_PATH)||!GetVolumeInformationW(a,nullptr,0,&sourceVolume,nullptr,nullptr,nullptr,0)||!GetVolumeInformationW(b,nullptr,0,&targetVolume,nullptr,nullptr,nullptr,0)||sourceVolume!=targetVolume) throw Error(Foldera::I18n::text("ui.db8ef544aaeb"));
#else
    Q_UNUSED(source);Q_UNUSED(directory);
#endif
}
void save(const QString& path,const QByteArray& data) {QSaveFile output(path);if(!output.open(QIODevice::WriteOnly)||output.write(data)!=data.size()||!output.commit()) throw Error(output.errorString());}
}
QString FileOperations::libraryPath(qint64 root) const {for(const auto& row:catalog.roots(true)) if(row.value("id").toInteger()==root) return row.value("path").toString();throw Error(Foldera::I18n::text("ui.c3f5875ec063"));}
QJsonObject FileOperations::exportCopies(const Rows& rows,const QString& target,const FileTask& task) {
    struct Item {QString source,destination;};QList<Item> plan;QSet<QString> reserved;int skipped=0,count=0;
    for(const auto& row:rows) {const auto source=catalog.pathFor(row);if(!QFileInfo(source).isFile()) {++skipped;continue;}validateLogicalPath(row.value("rel_path").toString());const auto original=QDir(target).filePath(row.value("rel_path").toString());if(!within(original,target)||canonical(original)==canonical(target)) throw Error(Foldera::I18n::text("ui.11fc2df19fcd"));auto destination=original;int n=2;while(QFileInfo::exists(destination)||reserved.contains(canonical(destination))) destination=uniqueName(original,n++);reserved.insert(canonical(destination));plan.append({source,destination});}
    QJsonArray failed;bool cancelled=false;
    for(const auto& item:plan) {
        if(task.cancelled()) {cancelled=true;break;}
        QFile input(item.source),output(item.destination);bool created=false;
        try {
            task.progress(Foldera::I18n::text("ui.082d2c59dd0c")+QFileInfo(item.source).fileName());task.check();
            if(!within(item.destination,target)) throw Error(Foldera::I18n::text("ui.e4eb83d322bc"));
            if(!QDir().mkpath(QFileInfo(item.destination).path())) throw Error(Foldera::I18n::text("ui.46dd0b22a695"));
            if(!input.open(QIODevice::ReadOnly)) throw Error(input.errorString());
            if(!output.open(QIODevice::WriteOnly|QIODevice::NewOnly)) throw Error(output.errorString());created=true;
            while(!input.atEnd()) {task.check();const auto block=input.read(1024*1024);if(block.isEmpty()&&input.error()!=QFileDevice::NoError) throw Error(input.errorString());if(output.write(block)!=block.size()) throw Error(output.errorString());}
            task.check();if(!output.flush()) throw Error(output.errorString());output.setFileTime(input.fileTime(QFileDevice::FileModificationTime),QFileDevice::FileModificationTime);output.setFileTime(input.fileTime(QFileDevice::FileAccessTime),QFileDevice::FileAccessTime);output.close();QFile::setPermissions(item.destination,QFileInfo(item.source).permissions());++count;
        } catch(const std::exception&) {
            output.close();if(created)QFile::remove(item.destination);
            if(task.cancelled()) {cancelled=true;break;}
            failed.append(QFileInfo(item.source).fileName());
        }
    }
    return {{"count",count},{"skipped",skipped},{"failed",failed},{"cancelled",cancelled},{"unprocessed",plan.size()-count-failed.size()}};
}
int FileOperations::renameMany(const QJsonArray& changes) {
    if(changes.size()==2&&!changes.first().isArray()) return renameMany(QJsonArray{QJsonValue(changes)});
    if(!changes.isEmpty()&&catalog.managed(catalog.asset(changes.first().toArray().first().toInteger()).value("root_id").toInteger())) return ownedRename(changes);
    struct Item {qint64 id;QString source,destination,stage,root;int at=0;};QList<Item> plan;QSet<QString> sources,destinations;QSet<qint64> ids;
    for(const auto& value:changes) {
        const auto pair=value.toArray();if(pair.size()!=2) throw Error(Foldera::I18n::text("error.invalid_rename_operation"));auto id=pair[0].toInteger();const auto name=pair[1].toString();validateFilename(name);if(ids.contains(id)) throw Error(Foldera::I18n::text("error.duplicate_asset_in_rename_operation"));ids.insert(id);
        const auto row=catalog.asset(id);const auto src=catalog.pathFor(row);if(!QFileInfo(src).isFile()) throw Error(Foldera::I18n::text("ui.a392dc4d2d23")+src);
        const auto dst=QFileInfo(src).dir().filePath(name);if(QDir::fromNativeSeparators(src)==QDir::fromNativeSeparators(dst)) continue;
        const auto key=canonical(dst);if(destinations.contains(key)) throw Error(Foldera::I18n::text("ui.cf789ed04abe")+name);destinations.insert(key);sources.insert(canonical(src));
        plan.append({id,src,dst,QFileInfo(src).dir().filePath(".foldera-rename-"+token()+"."+QFileInfo(src).suffix()),row.value("root_path").toString(),0});
    }
    for(const auto& item:plan) if(QFileInfo::exists(item.destination)&&!sources.contains(canonical(item.destination))) throw Error(Foldera::I18n::text("ui.a83af7c20904")+QFileInfo(item.destination).fileName());
    try {
        for(auto& item:plan) {renamePath(item.source,item.stage);item.at=1;}
        for(auto& item:plan) {renamePath(item.stage,item.destination);item.at=2;}
        catalog.transaction([&]{
            for(const auto& item:plan) catalog.execute("UPDATE assets SET rel_path=? WHERE id=?",{".foldera-pending/"+token(),item.id});
            for(const auto& item:plan) catalog.execute("UPDATE assets SET rel_path=?,name=?,mtime_ns=? WHERE id=?",{QDir(item.root).relativeFilePath(item.destination),QFileInfo(item.destination).fileName(),modifiedNs(item.destination),item.id});
        });
    } catch(...) {
        auto original=std::current_exception();QStringList failures;
        for(auto& item:plan) if(item.at==2) {try {renamePath(item.destination,item.stage);item.at=1;}catch(const Error& e) {failures<<e.message;}}
        for(auto& item:plan) if(item.at==1) {try {renamePath(item.stage,item.source);}catch(const Error& e) {failures<<e.message;}}
        if(!failures.isEmpty()) throw Error(Foldera::I18n::text("ui.301a44871653")+failures.join('\n'));std::rethrow_exception(original);
    }
    return int(plan.size());
}
QJsonObject FileOperations::moveMany(const QJsonArray& changes,bool uniqueNames,const QJsonObject& orderState) {
    if(changes.size()==2&&!changes.first().isArray()) return moveMany(QJsonArray{QJsonValue(changes)},uniqueNames,orderState);
    if(!changes.isEmpty()&&catalog.managed(catalog.asset(changes.first().toArray().first().toInteger()).value("root_id").toInteger())) return ownedMove(changes,uniqueNames,true,orderState);
    struct Item {QJsonObject row;QString src,dst,root;};QList<Item> plan;QSet<QString> reserved;QSet<qint64> ids;int renamed=0;
    for(const auto& value:changes) {
        const auto change=value.toArray();if(change.size()!=2) throw Error(Foldera::I18n::text("error.invalid_move_operation"));const auto id=change[0].toInteger();if(ids.contains(id)) throw Error(Foldera::I18n::text("error.duplicate_asset_in_move_operation"));ids.insert(id);
        const auto row=catalog.asset(id);const auto src=catalog.pathFor(row);auto dst=QFileInfo(change[1].toString()).absoluteFilePath();const auto root=libraryPath(row.value("root_id").toInteger());
        if(!QFileInfo(src).isFile()) throw Error(Foldera::I18n::text("ui.fc5fee638483")+row.value("name").toString());
        if(!QFileInfo(dst).dir().exists()||!within(dst,root)) throw Error(Foldera::I18n::text("ui.95c8eccbec70"));
        if(canonical(src)==canonical(dst)) continue;sameVolume(src,QFileInfo(dst).absolutePath());const auto original=dst;int n=2;
        while(QFileInfo::exists(dst)||reserved.contains(canonical(dst))||!catalog.query("SELECT 1 FROM assets WHERE root_id=? AND rel_path=? AND id<>?",{row.value("root_id"),QDir(root).relativeFilePath(dst),id}).isEmpty()) {if(!uniqueNames) throw Error(Foldera::I18n::text("ui.876d99a02959")+QFileInfo(dst).fileName());dst=uniqueName(original,n++);}
        renamed+=int(dst!=original);reserved.insert(canonical(dst));plan.append({row,src,dst,root});
    }
    int moved=0;QJsonObject ordering;try {
        for(const auto& item:plan) {renamePath(item.src,item.dst);++moved;}
        catalog.transaction([&]{Rows movedRows;for(const auto& item:plan) {const auto relative=QDir(item.root).relativeFilePath(item.dst);catalog.execute("UPDATE assets SET rel_path=?,name=? WHERE id=?",{relative,QFileInfo(item.dst).fileName(),item.row.value("id")});movedRows.append({{"root_id",item.row.value("root_id")},{"id",item.row.value("id")},{"from",item.row.value("rel_path")},{"to",relative}});}ordering=Detail::applyMovedAssetOrder(catalog,movedRows,orderState);});
    }catch(...) {auto original=std::current_exception();QStringList failures;for(int i=moved-1;i>=0;--i) {try {renamePath(plan[i].dst,plan[i].src);}catch(const Error& e) {failures<<e.message;}}if(!failures.isEmpty()) throw Error(Foldera::I18n::text("ui.9ac921ecde26")+failures.join('\n'));std::rethrow_exception(original);}
    QJsonArray undo,redo;for(const auto& item:plan) {undo.append(QJsonArray{item.row.value("id"),QDir::toNativeSeparators(item.src)});redo.append(QJsonArray{item.row.value("id"),QDir::toNativeSeparators(item.dst)});}ordering["count"]=moved;ordering["renamed"]=renamed;ordering["undo"]=undo;ordering["redo"]=redo;return ordering;
}
QJsonObject FileOperations::importFiles(const QStringList& sources,const QString& target,qint64 root,const FileTask& task) {
    if(catalog.managed(root)) return ownedImport(sources,target,root,task);
    const auto base=libraryPath(root);if(!QFileInfo(target).isDir()||!within(target,base)) throw Error(Foldera::I18n::text("ui.292a9be1f397"));
    struct Item {QString src,dst;};QList<Item> plan;QSet<QString> reserved,seen;QJsonArray files,dirs,existing;
    const QSet<QString> ignoredDirs{".git",".svn",".venv","venv","node_modules","__pycache__","$RECYCLE.BIN","System Volume Information",".foldera"};const QSet<QString> ignoredFiles{"desktop.ini","Thumbs.db",".DS_Store"};
    auto unique=[&](QString path){const auto first=path;int n=2;while(QFileInfo::exists(path)||reserved.contains(canonical(path))) path=uniqueName(first,n++);reserved.insert(canonical(path));return path;};
    for(const auto& raw:sources) {
        task.check();if(seen.contains(raw)) continue;seen.insert(raw);const QFileInfo info(raw);if(!info.exists()||info.isSymLink()) continue;const auto src=info.absoluteFilePath();
        if(info.isFile()&&mediaKind(info.suffix()).isEmpty()) continue;
        if(info.isDir()&&within(base,src)) {if(canonical(src)==canonical(target)) continue;throw Error(Foldera::I18n::text("ui.953b664e5003"));}
        auto destination=QDir(target).filePath(info.fileName());if(canonical(src)==canonical(destination)) {existing.append(QDir::toNativeSeparators(src));continue;}destination=unique(destination);
        if(info.isFile()) {plan.append({src,destination});continue;}
        plan.append({{},destination});
        std::function<void(const QString&)> walk=[&](const QString& directory){task.check();const auto relative=QDir(src).relativeFilePath(directory);const auto dest=relative=="."?destination:QDir(destination).filePath(relative);const auto entries=QDir(directory).entryInfoList(QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System,QDir::NoSort);QStringList children;
            for(const auto& e:entries) {if(e.isSymLink()) continue;const auto name=e.fileName();if(e.isDir()) {if(ignoredDirs.contains(name)||name.startsWith('.')) continue;plan.append({{},QDir(dest).filePath(name)});children.append(e.absoluteFilePath());}else if(!mediaKind(e.suffix()).isEmpty()&&!ignoredFiles.contains(name)&&!name.startsWith('.')&&!name.startsWith("~$")) plan.append({e.absoluteFilePath(),QDir(dest).filePath(name)});}
            for(const auto& child:children) walk(child);
        };walk(src);
    }
    auto removeCopies=[&]{for(auto i=files.end();i!=files.begin();) {const auto item=(--i)->toObject();const auto path=item.value("path").toString();if(QFileInfo::exists(path)&&QFileInfo(path).size()==item.value("size").toInteger()&&modifiedNs(path)==item.value("mtime_ns").toInteger()) QFile::remove(path);}for(auto i=dirs.end();i!=dirs.begin();) QDir().rmdir((--i)->toString());};
    try {
        int total=0,count=0;for(const auto& item:plan) if(!item.src.isEmpty()) ++total;QElapsedTimer timer;timer.start();
        for(const auto& item:plan) {
            task.check();if(!within(item.dst,base)) throw Error(Foldera::I18n::text("ui.8a9e045898e6"));
            if(item.src.isEmpty()) {if(!QFileInfo::exists(item.dst)) {if(!QDir().mkdir(item.dst)) throw Error(Foldera::I18n::text("ui.780b9d2f0512")+item.dst);dirs.append(QDir::toNativeSeparators(item.dst));}continue;}
            ++count;if(timer.elapsed()>60||count==total||count==1) {task.progress(Foldera::I18n::text("ui.490e29cd9f1c").arg(count).arg(total).arg(QFileInfo(item.src).fileName()));timer.restart();}
            const auto temporary=QFileInfo(item.dst).dir().filePath(".foldera-import-"+token()+".tmp");
            try {
                QFile input(item.src),output(temporary);if(!input.open(QIODevice::ReadOnly)) throw Error(input.errorString());if(!output.open(QIODevice::WriteOnly|QIODevice::NewOnly)) throw Error(output.errorString());
                while(!input.atEnd()) {task.check();const auto block=input.read(1024*1024);if(block.isEmpty()&&input.error()!=QFileDevice::NoError) throw Error(input.errorString());if(output.write(block)!=block.size()) throw Error(output.errorString());}
                if(!output.flush()) throw Error(output.errorString());output.setFileTime(input.fileTime(QFileDevice::FileModificationTime),QFileDevice::FileModificationTime);output.setFileTime(input.fileTime(QFileDevice::FileAccessTime),QFileDevice::FileAccessTime);output.setPermissions(input.permissions());output.close();input.close();renamePath(temporary,item.dst);
                files.append(QJsonObject{{"path",QDir::toNativeSeparators(item.dst)},{"size",QFileInfo(item.dst).size()},{"mtime_ns",modifiedNs(item.dst)}});
            }catch(...) {QFile::remove(temporary);throw;}
        }
    }catch(...) {removeCopies();throw;}
    return {{"count",files.size()},{"files",files},{"directories",dirs},{"existing",existing},{"root_id",root},{"target",QDir::toNativeSeparators(QFileInfo(target).absoluteFilePath())},{"sources",QJsonArray::fromStringList(sources)}};
}
QString FileOperations::imageBackupDirectory(const QJsonObject& row) const {
    const auto uid=row.value("uid").toString();const auto owner=uid.isEmpty()?catalog.dataDirectory:libraryPath(row.value("root_id").toInteger());
    const auto parent=QDir(owner).filePath(uid.isEmpty()?"edit-originals":".originals");
    if(!uid.isEmpty()&&!QRegularExpression("^[0-9a-f]{32}$").match(uid).hasMatch())throw Error(Foldera::I18n::text("error.invalid_backup_uid"));
    const auto base=QDir(parent).filePath(uid.isEmpty()?QString::number(row.value("root_id").toInteger())+"-"+QString::number(row.value("id").toInteger()):uid);
    if(!within(parent,owner)||!within(base,parent)||canonical(base)==canonical(parent)||QFileInfo(parent).isSymLink()||QFileInfo(base).isSymLink())throw Error(Foldera::I18n::text("ui.ec5da30dcee3"));
    return base;
}
void FileOperations::removeImageBackups(const QJsonObject& row) {
    const auto base=imageBackupDirectory(row);const auto parent=QFileInfo(base).absolutePath();
    if(!QFileInfo::exists(base))return;
    QLockFile lock(base+"/edit.lock");if(!lock.tryLock(0))throw Error(Foldera::I18n::text("ui.6c93820aa661"));
    if(!within(base,parent)||canonical(base)==canonical(parent)||QFileInfo(base).isSymLink())throw Error(Foldera::I18n::text("ui.b00464cdfd66"));
    QDirIterator entries(base,QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System,QDirIterator::Subdirectories);
    while(entries.hasNext()) {entries.next();if(entries.fileInfo().isSymLink()||!within(entries.filePath(),base))throw Error(Foldera::I18n::text("ui.244d8651d5b7"));}
    for(const auto& entry:QDir(base).entryInfoList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System)) {
        if(entry.fileName()=="edit.lock")continue;
        if(!(entry.isDir()?QDir(entry.absoluteFilePath()).removeRecursively():QFile::remove(entry.absoluteFilePath())))throw Error(Foldera::I18n::text("ui.2c19ba25bed3"));
    }
    lock.unlock();if(!QDir().rmdir(base))throw Error(Foldera::I18n::text("ui.031ccbb5dc0e"));
}
QJsonObject FileOperations::deleteRemovedAssets(qint64 root,const QJsonArray& ids) {
    const auto base=libraryPath(root);const bool owned=catalog.managed(root);
    Rows plan;QSet<qint64> seen;
    for(const auto& value:ids) {
        const auto id=value.toInteger();if(seen.contains(id)) continue;seen.insert(id);
        const auto row=catalog.asset(id);
        if(row.isEmpty()||row.value("root_id").toInteger()!=root||row.value("hidden").toInt()!=1)
            throw Error(Foldera::I18n::text("ui.e94c0a4ab119"));
        const auto path=catalog.pathFor(row);const QFileInfo info(path);
        if(!within(path,owned?base+"/images":base)||canonical(path)==canonical(base)||info.isSymLink()||(info.exists()&&!info.isFile()))
            throw Error(Foldera::I18n::text("ui.df984fa3149a"));
        plan.append(row);
    }
    int count=0;QJsonArray failed;
    for(const auto& row:plan) {
        const auto id=row.value("id").toInteger();const auto path=catalog.pathFor(row);
        try {
            catalog.transaction([&] {
                const auto deleted=catalog.execute("DELETE FROM assets WHERE id=? AND root_id=? AND hidden=1",{id,root});
                if(deleted.value("rowcount").toInt()!=1) throw Error(Foldera::I18n::text("ui.b435a40afb4e"));
                catalog.execute("INSERT INTO owned_library_dirty(root_id) VALUES(?) ON CONFLICT(root_id) DO UPDATE SET revision=owned_library_dirty.revision+1",{root});
                // Finish SQL validation before unlinking. A file that cannot be
                // deleted keeps its catalog record through transaction rollback.
                removeImageBackups(row);
                if(QFileInfo::exists(path)&&!QFile::remove(path)) throw Error(Foldera::I18n::text("ui.36b9e3503e45"));
            });
            ++count;
        } catch(const std::exception&) {
            // A JSON sync failure after commit leaves a durable dirty record;
            // the asset itself has already been deleted and cannot be undone.
            if(catalog.asset(id).isEmpty()) ++count;else failed.append(row.value("name"));
        }
    }
    return {{"count",count},{"failed",failed},{"silent_completion",true}};
}
QJsonObject FileOperations::undoImport(const QJsonObject& result) {
    if(result.value("owned").toBool()) return ownedUndoImport(result);
    const auto root=result.value("root_id").toInteger();const auto base=libraryPath(root);QStringList removed;int preserved=0;
    for(const auto& value:result.value("files").toArray()) {const auto row=value.toObject();const auto path=row.value("path").toString();if(!within(path,base)) {++preserved;continue;}if(!QFileInfo::exists(path)) continue;if(QFileInfo(path).size()==row.value("size").toInteger()&&modifiedNs(path)==row.value("mtime_ns").toInteger()) {if(!row.value("original_path").toString().isEmpty()) {if(!Detail::restoreImportedOriginal(path,row.value("original_path").toString())){++preserved;continue;}}else if(!QFile::remove(path)) throw Error(Foldera::I18n::text("ui.f2139e1c2ade")+path);removed.append(QDir(base).relativeFilePath(path));}else ++preserved;}
    catalog.transaction([&]{for(const auto& path:removed) catalog.execute("DELETE FROM assets WHERE root_id=? AND rel_path=?",{root,path});});
    const auto directories=result.value("directories").toArray();for(auto i=directories.end();i!=directories.begin();) {const auto path=(--i)->toString();if(within(path,base)&&canonical(path)!=canonical(base)) QDir().rmdir(path);}
    return {{"removed",removed.size()},{"preserved",preserved}};
}
void FileOperations::remapFolder(qint64 root,const QString& oldPath,const QString& newPath) {
    const auto activeOnly=catalog.managed(root)?QString(" AND hidden=0"):QString();
    const auto oldScope="folder:"+oldPath,newScope="folder:"+newPath;
    catalog.execute("UPDATE OR REPLACE asset_order SET scope=? || substr(scope,?) WHERE root_id=? AND asset_id IN (SELECT id FROM assets WHERE root_id=? AND trash_group=''"+activeOnly+") AND (scope=? OR (scope>=? AND scope<?))",{newScope,oldScope.size()+1,root,root,oldScope,oldScope+'/',oldScope+'0'});
    for(const auto& row:catalog.query("SELECT id,rel_path FROM assets WHERE root_id=? AND trash_group=''"+activeOnly,{root})) {const auto rel=row.value("rel_path").toString();if(rel.startsWith(oldPath+'/')) catalog.execute("UPDATE assets SET rel_path=? WHERE id=?",{newPath+rel.mid(oldPath.size()),row.value("id")});}
    for(const auto& table:{"folders","folder_settings","folder_order"}) {
        for(auto row:catalog.query("SELECT * FROM "+QString(table)+" WHERE root_id=?",{root})) {const auto rel=row.value("rel_path").toString();if(!underRelative(rel,oldPath)) continue;catalog.execute("DELETE FROM "+QString(table)+" WHERE root_id=? AND rel_path=?",{root,rel});const auto changed=newPath+rel.mid(oldPath.size());
            if(QString(table)=="folders") catalog.execute("INSERT OR IGNORE INTO folders(root_id,rel_path) VALUES(?,?)",{root,changed});
            else if(QString(table)=="folder_settings") catalog.execute("INSERT OR REPLACE INTO folder_settings(root_id,rel_path,color,icon) VALUES(?,?,?,?)",{root,changed,row.value("color"),row.value("icon").toString()});
            else catalog.execute("INSERT OR REPLACE INTO folder_order(root_id,rel_path,position) VALUES(?,?,?)",{root,changed,row.value("position")});
        }
    }
}
QJsonObject FileOperations::renameDirectory(qint64 root,const QString& relative,const QString& name) {
    if(catalog.managed(root)) return ownedRenameFolder(root,relative,name);
    validateFilename(name);const auto base=libraryPath(root),src=QDir(base).filePath(relative);topFolders({relative});if(!within(src,base)||!QFileInfo(src).isDir()||QFileInfo(src).isSymLink()) throw Error(Foldera::I18n::text("ui.2e8d5bf6dc51"));
    const auto dst=QFileInfo(src).dir().filePath(name);if(QFileInfo(src).fileName()==name) return {{"count",0}};if(QFileInfo::exists(dst)&&canonical(dst)!=canonical(src)) throw Error(Foldera::I18n::text("ui.c516677b560d"));
    const auto newRel=QDir(base).relativeFilePath(dst);const auto folders=catalog.folderPaths(root);renamePath(src,dst);
    try {catalog.transaction([&]{remapFolder(root,relative,newRel);for(const auto& folder:folders) {const auto changed=underRelative(folder,relative)?newRel+folder.mid(relative.size()):folder;catalog.execute("INSERT OR IGNORE INTO folders(root_id,rel_path) VALUES(?,?)",{root,changed});}});}catch(...) {renamePath(dst,src);throw;}
    return {{"count",1},{"root_id",root},{"old",relative},{"new",newRel}};
}
QStringList FileOperations::topFolders(const QStringList& paths) {
    auto sorted=paths;sorted.removeDuplicates();std::sort(sorted.begin(),sorted.end(),[](const QString& a,const QString& b){return a.count('/')==b.count('/')?a.toCaseFolded()<b.toCaseFolded():a.count('/')<b.count('/');});QStringList result;
    for(const auto& raw:sorted) {const auto rel=QDir::fromNativeSeparators(raw);if(rel.isEmpty()||rel=="."||QDir::isAbsolutePath(rel)||rel.split('/').contains("..")) throw Error(Foldera::I18n::text("ui.3bbaa1118587"));bool nested=false;for(const auto& p:result) if(underRelative(rel,p)) {nested=true;break;}if(!nested) result.append(rel);}return result;
}
QJsonObject FileOperations::moveFolders(qint64 root,const QStringList& paths,const QString& target,const QJsonArray& given) {
    if(catalog.managed(root)) return ownedMoveFolders(root,paths,target,given);
    const auto base=libraryPath(root);QJsonArray pairs=given;
    if(pairs.isEmpty()) {if(!within(target,base)||!QFileInfo(target).isDir()) throw Error(Foldera::I18n::text("ui.987ef2a063de"));for(const auto& rel:topFolders(paths)) pairs.append(QJsonArray{rel,QDir(base).relativeFilePath(QDir(target).filePath(QFileInfo(rel).fileName()))});}
    QJsonArray actual;QSet<QString> destinations;
    for(const auto& value:pairs) {const auto pair=value.toArray();if(pair.size()!=2) throw Error(Foldera::I18n::text("error.invalid_folder_move"));const auto old=pair[0].toString(),next=pair[1].toString();topFolders({old});topFolders({next});const auto src=QDir(base).filePath(old),dst=QDir(base).filePath(next);if(canonical(src)==canonical(dst)) continue;
        if(!within(src,base)||!within(dst,base)||canonical(src)==canonical(base)||canonical(dst)==canonical(base)) throw Error(Foldera::I18n::text("ui.91400344b8b0"));
        if(!QFileInfo(src).isDir()||QFileInfo(src).isSymLink()) throw Error(Foldera::I18n::text("ui.38dea1871f74"));if(within(dst,src)) throw Error(Foldera::I18n::text("ui.0c97f363f2ea"));
        if(QFileInfo::exists(dst)||destinations.contains(canonical(dst))) throw Error(Foldera::I18n::text("ui.1ec9fae41508")+QFileInfo(dst).fileName());if(!QFileInfo(dst).dir().exists()) throw Error(Foldera::I18n::text("ui.7cd75ae2b8f0"));sameVolume(src,QFileInfo(dst).absolutePath());destinations.insert(canonical(dst));actual.append(pair);
    }
    int moved=0;try {catalog.transaction([&]{for(const auto& value:actual) {auto p=value.toArray();renamePath(QDir(base).filePath(p[0].toString()),QDir(base).filePath(p[1].toString()));++moved;remapFolder(root,p[0].toString(),p[1].toString());}});}catch(...) {for(int i=moved-1;i>=0;--i) {auto p=actual[i].toArray();renamePath(QDir(base).filePath(p[1].toString()),QDir(base).filePath(p[0].toString()));}throw;}
    return {{"pairs",actual},{"count",actual.size()}};
}
QJsonObject FileOperations::moveItems(qint64 root,const QStringList& paths,const QString& target,const QJsonArray& changes,const QJsonArray& pairs,bool uniqueNames,const QJsonObject& orderState) {
    for(const auto& value:changes){const auto pair=value.toArray();if(pair.size()!=2)throw Error(Foldera::I18n::text("error.invalid_move"));if(catalog.asset(pair[0].toInteger()).value("root_id").toInteger()!=root)throw Error(Foldera::I18n::text("error.mixed_library_move"));}
    QJsonObject folders,assets;
    if(catalog.managed(root)) {
        // Both logical moves commit once; a failed asset move rolls back the folders too.
        catalog.transaction([&]{
            if(!paths.isEmpty()||!pairs.isEmpty())folders=ownedMoveFolders(root,paths,target,pairs,false);
            assets=ownedMove(changes,uniqueNames,false,orderState);
        });
    } else {
        if(!paths.isEmpty()||!pairs.isEmpty())folders=moveFolders(root,paths,target,pairs);
        try {assets=moveMany(changes,uniqueNames,orderState);}
        catch(...) {
            QJsonArray reverse;for(const auto& value:folders.value("pairs").toArray()){const auto p=value.toArray();reverse.prepend(QJsonArray{p[1],p[0]});}
            if(!reverse.isEmpty())moveFolders(root,{},QString(),reverse);
            throw;
        }
    }
    assets["pairs"]=folders.value("pairs");
    assets["count"]=assets.value("count").toInt()+folders.value("count").toInt();
    return assets;
}
QJsonObject FileOperations::deleteFolders(qint64 root,const QStringList& paths) {
    if(catalog.managed(root)) return ownedDeleteFolders(root,paths);
    const auto base=libraryPath(root);const auto rels=topFolders(paths);QStringList absolute;
    for(const auto& rel:rels) {const auto path=QDir(base).filePath(rel);if(!within(path,base)||canonical(path)==canonical(base)||QFileInfo(path).isSymLink()||!QFileInfo(path).isDir()) throw Error(Foldera::I18n::text("ui.ae485e43acec"));absolute.append(path);}
    bool failed=false;
#ifdef Q_OS_WIN
    QString names;for(const auto& path:absolute) {names+=QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());names+=QChar(0);}names+=QChar(0);
    SHFILEOPSTRUCTW op{};op.wFunc=FO_DELETE;op.pFrom=reinterpret_cast<LPCWSTR>(names.utf16());op.fFlags=FOF_ALLOWUNDO|FOF_NOCONFIRMATION|FOF_NOERRORUI;const auto code=SHFileOperationW(&op);failed=code||op.fAnyOperationsAborted;
#else
    for(const auto& path:absolute) if(!QFile::moveToTrash(path)) failed=true;
#endif
    QStringList removed;for(const auto& rel:rels) if(!QFileInfo::exists(QDir(base).filePath(rel))) removed.append(rel);
    catalog.transaction([&]{for(const auto& rel:removed) {
        for(const auto& row:catalog.query("SELECT id,rel_path FROM assets WHERE root_id=?",{root})) if(row.value("rel_path").toString().startsWith(rel+'/')) catalog.execute("DELETE FROM assets WHERE id=?",{row.value("id")});
        for(const auto& table:{"folders","folder_settings","folder_order"}) for(const auto& row:catalog.query("SELECT rel_path FROM "+QString(table)+" WHERE root_id=?",{root})) if(underRelative(row.value("rel_path").toString(),rel)) catalog.execute("DELETE FROM "+QString(table)+" WHERE root_id=? AND rel_path=?",{root,row.value("rel_path")});
    }});
    QJsonArray failures;for(const auto& rel:rels)if(!removed.contains(rel))failures.append(rel);Q_UNUSED(failed);return {{"count",removed.size()},{"failed",failures},{"paths",QJsonArray::fromStringList(removed)}};
}
void FileOperations::exportMetadata(const Rows& rows,const QString& destination) {
    if(QFileInfo(destination).suffix().compare("csv",Qt::CaseInsensitive)==0) {
        auto csv=[](QString value){if(value.contains('"')||value.contains(',')||value.contains('\r')||value.contains('\n')) {value.replace("\"","\"\"");value='"'+value+'"';}return value;};QString text=Foldera::I18n::text("ui.3e2681a3047f");
        for(const auto& row:rows) {QStringList tags;for(const auto& tag:row.value("tags").toArray()) tags.append(tag.toString());QStringList values{row.value("name").toString(),catalog.pathFor(row),row.value("ext").toString(),QString::number(row.value("size").toInteger()),QString::number(row.value("width").toInt()),QString::number(row.value("height").toInt()),tags.join("; "),QString::number(row.value("rating").toInt()),QString::number(row.value("favorite").toInt()),row.value("note").toString(),row.value("source").toString()};for(auto& value:values) value=csv(value);text+=values.join(',')+"\r\n";}
        save(destination,QByteArray::fromHex("efbbbf")+text.toUtf8());return;
    }
    QJsonArray items;for(const auto& row:rows) {QJsonObject item{{"path",catalog.pathFor(row)},{"root_name",row.value("root_name")},{"rel_path",row.value("rel_path")}};for(const auto& key:{"tags","rating","favorite","note","source","hidden"}) item[key]=row.value(key);items.append(item);}save(destination,QJsonDocument(QJsonObject{{"format","foldera-metadata"},{"version",1},{"assets",items}}).toJson(QJsonDocument::Indented));
}
QJsonObject FileOperations::importMetadata(const QString& filename,qint64 root) {
    QFile input(filename);if(!input.open(QIODevice::ReadOnly)) throw Error(input.errorString());auto bytes=input.readAll();if(bytes.startsWith(QByteArray::fromHex("efbbbf"))) bytes.remove(0,3);QJsonParseError error;auto doc=QJsonDocument::fromJson(bytes,&error);auto content=doc.object();
    if(error.error!=QJsonParseError::NoError||content.value("format")!="foldera-metadata"||content.value("version").toInt()!=1||!content.value("assets").isArray()) throw Error(Foldera::I18n::text("ui.90cf93eb4b89"));
    QMap<QString,QJsonObject> byPath;QJsonObject scope;if(root) scope["root_id"]=root;auto rows=catalog.assets(scope);scope["view"]="removed";rows+=catalog.assets(scope);for(const auto& row:rows) byPath[canonical(catalog.pathFor(row))]=row;
    QJsonArray plan;const auto records=content.value("assets").toArray();for(const auto& record:records) {
        if(!record.isObject()||!record.toObject().value("path").isString()) throw Error(Foldera::I18n::text("ui.ec8da5d974a7"));const auto item=record.toObject();auto found=byPath.constFind(canonical(item.value("path").toString()));if(found==byPath.cend()) continue;
        const auto tags=item.value("tags").toArray();if(item.contains("tags")&&!item.value("tags").isArray()) throw Error(Foldera::I18n::text("ui.0bbaff8a586d"));for(const auto& tag:tags) if(!tag.isString()) throw Error(Foldera::I18n::text("ui.0bbaff8a586d"));
        const auto rating=item.value("rating").toDouble(0);if((item.contains("rating")&&!item.value("rating").isDouble())||rating<0||rating>5||rating!=int(rating)) throw Error(Foldera::I18n::text("ui.84619c3c0612"));
        auto truth=[](const QJsonValue& v){return v.isBool()?v.toBool():v.isDouble()?v.toDouble()!=0:v.isString()?!v.toString().isEmpty():v.isArray()?!v.toArray().isEmpty():v.isObject()?!v.toObject().isEmpty():false;};
        plan.append(QJsonObject{{"id",found->value("id")},{"root_id",found->value("root_id")},{"uid",found->value("uid")},{"instance_id",found->value("instance_id")},{"tags",tags},{"rating",int(rating)},{"favorite",int(truth(item.value("favorite")))},{"hidden",int(truth(item.value("hidden")))},{"note",item.value("note").toString()},{"source",item.value("source").toString()}});
    }
    catalog.restore(plan);return {{"imported",plan.size()},{"skipped",records.size()-plan.size()}};
}
}
