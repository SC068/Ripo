#include "ui_language.h"
#include "original_transfer.h"
#include "clipboard_images.h"
#include "file_operations.h"
#include "move_order.h"
#include "media_metadata.h"
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QUuid>
#include <QtCore/QJsonDocument>
namespace Foldera {
namespace {
bool under(const QString& path,const QString& parent) {return path==parent||path.startsWith(parent+'/');}
QString relativeTarget(const QString& base,const QString& target) {
    auto rel=QDir::fromNativeSeparators(QDir(base).relativeFilePath(QDir::cleanPath(target)));if(rel==".") rel.clear();
    if(!rel.isEmpty()) validateLogicalPath(rel);
    return rel;
}
bool hasFolder(Catalog& catalog,qint64 root,const QString& rel) {
    return rel.isEmpty()||catalog.folderPaths(root).contains(rel);
}
QString available(Catalog& catalog,qint64 root,const QString& requested,qint64 except=0) {
    auto path=requested;int suffix=2;
    while(!catalog.query("SELECT 1 FROM assets WHERE root_id=? AND rel_path=? AND id<>?",{root,path,except}).isEmpty()) {
        const QFileInfo info(requested);const auto parent=info.path()=="."?QString():info.path()+'/';
        path=parent+info.completeBaseName()+QString(" (%1)").arg(suffix++)+(info.suffix().isEmpty()?QString():'.'+info.suffix());
    }
    return path;
}
}
int FileOperations::ownedRename(const QJsonArray& changes) {
    struct Item {QJsonObject row;QString name,path;};QList<Item> plan;QSet<QString> targets;
    for(const auto& value:changes) {const auto pair=value.toArray();if(pair.size()!=2) throw Error(Foldera::I18n::text("error.invalid_rename"));
        const auto row=catalog.asset(pair[0].toInteger());const auto name=pair[1].toString();validateFilename(name);
        if(!catalog.managed(row.value("root_id").toInteger())) throw Error(Foldera::I18n::text("error.mixed_library_rename"));
        const auto old=row.value("rel_path").toString();const auto parent=QFileInfo(old).path();
        const auto path=(parent=="."?QString():parent+'/')+name;
        const auto key=QString::number(row.value("root_id").toInteger())+'/'+path.toCaseFolded();
        if(targets.contains(key)) throw Error(Foldera::I18n::text("ui.241e2b37366c"));targets.insert(key);
        if(path!=old) plan.append({row,name,path});
    }
    catalog.transaction([&] {
        for(const auto& item:plan) catalog.execute("UPDATE assets SET rel_path=? WHERE id=?",{".pending/"+QUuid::createUuid().toString(QUuid::Id128),item.row.value("id")});
        for(const auto& item:plan) catalog.execute("UPDATE assets SET name=?,rel_path=? WHERE id=?",{item.name,item.path,item.row.value("id")});
    });return plan.size();
}
QJsonObject FileOperations::ownedMove(const QJsonArray& changes,bool uniqueNames,bool commit,const QJsonObject& orderState) {
    QJsonArray undo,redo;Rows moved;QJsonObject ordering;int renamed=0;
    const auto apply=[&] {
        for(const auto& value:changes) {const auto pair=value.toArray();if(pair.size()!=2) throw Error(Foldera::I18n::text("error.invalid_move"));
            const auto row=catalog.asset(pair[0].toInteger());const auto root=row.value("root_id").toInteger();
            if(!catalog.managed(root)) throw Error(Foldera::I18n::text("error.mixed_library_move"));
            if(!row.value("trash_group").toString().isEmpty())throw Error(Foldera::I18n::text("ui.8c8d4c5f2ac4"));
            const auto base=libraryPath(root),rel=relativeTarget(base,pair[1].toString());
            auto parent=QFileInfo(rel).path();if(parent==".") parent.clear();if(!hasFolder(catalog,root,parent)) throw Error(Foldera::I18n::text("ui.58806ebe0251"));
            validateFilename(QFileInfo(rel).fileName());
            const auto actual=available(catalog,root,rel,row.value("id").toInteger());
            if(!uniqueNames&&actual!=rel) throw Error(Foldera::I18n::text("ui.d1c20534e069"));renamed+=int(actual!=rel);
            if(actual==row.value("rel_path").toString()) continue;
            undo.append(QJsonArray{row.value("id"),QDir(base).filePath(row.value("rel_path").toString())});
            redo.append(QJsonArray{row.value("id"),QDir(base).filePath(actual)});
            catalog.execute("UPDATE assets SET rel_path=?,name=? WHERE id=?",{actual,QFileInfo(actual).fileName(),row.value("id")});
            moved.append({{"root_id",root},{"id",row.value("id")},{"from",row.value("rel_path")},{"to",actual}});
        }
        ordering=Detail::applyMovedAssetOrder(catalog,moved,orderState);
    };if(commit)catalog.transaction(apply);else apply();ordering["count"]=redo.size();ordering["renamed"]=renamed;ordering["undo"]=undo;ordering["redo"]=redo;return ordering;
}
QJsonObject FileOperations::ownedImport(const QStringList& sources,const QString& target,qint64 root,const FileTask& task) {
    const auto base=libraryPath(root),folder=relativeTarget(base,target);
    if(!hasFolder(catalog,root,folder)) throw Error(Foldera::I18n::text("ui.58806ebe0251"));
    QJsonArray files,dirs;
    auto result=[&] {return QJsonObject{{"owned",true},{"count",files.size()},{"files",files},{"directories",dirs},{"root_id",root},{"target",target}};};
    const auto before=catalog.folderPaths(root);
    try {
        std::function<void(const QString&,const QString&)> add=[&](const QString& path,const QString& parent) {
            task.check();const QFileInfo info(path);if(!info.exists()||info.isSymLink()) return;
            if(info.fileName().startsWith('.')||info.fileName()=="desktop.ini"||info.fileName()=="Thumbs.db") return;
            if(info.isDir()) {
                if(within(base,path)||within(path,base+"/images")||within(path,base+"/metadata")) throw Error(Foldera::I18n::text("ui.d5b677a63b16"));
                const auto rel=parent.isEmpty()?info.fileName():parent+'/'+info.fileName();
                if(!hasFolder(catalog,root,rel)) {catalog.createFolder(root,parent,info.fileName());dirs.append(rel);}
                for(const auto& child:QDir(path).entryInfoList(QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name)) add(child.absoluteFilePath(),rel);
            } else {
                if(mediaKind(info.suffix()).isEmpty()) return;
                task.progress(Foldera::I18n::text("ui.50ccd27ab140")+info.fileName());
                const auto rel=available(catalog,root,(parent.isEmpty()?QString():parent+'/')+info.fileName());
                const auto row=catalog.ownFile(root,path,rel);
                files.append(QJsonObject{{"id",row.value("id")},{"path",catalog.pathFor(row)},{"size",row.value("size")},{"mtime_ns",row.value("mtime_ns")}});
            }
        };
        QSet<QString> seen;for(const auto& path:sources) if(!seen.contains(canonical(path))) {seen.insert(canonical(path));add(path,folder);}
        task.check();return result();
    } catch(...) {ownedUndoImport(result());catalog.transaction([&]{for(const auto& rel:catalog.folderPaths(root)) if(!before.contains(rel)) catalog.execute("DELETE FROM folders WHERE root_id=? AND rel_path=?",{root,rel});});throw;}
}
QJsonObject FileOperations::importMovedFiles(const QStringList& sources,const QString& target,qint64 root,const FileTask& task) {
    const auto base=libraryPath(root),folder=relativeTarget(base,target);const bool owned=catalog.managed(root);
    if((owned&&!hasFolder(catalog,root,folder))||(!owned&&(!QFileInfo(target).isDir()||!within(target,base))))throw Error(I18n::text("bili.target_missing"));
    QJsonArray files,errors,dirs;QSet<QString> seen;
    const auto roots=catalog.roots(true);
    std::function<void(const QString&,const QString&)> add=[&](const QString& path,const QString& parent) {
        task.check();const QFileInfo info(path);if(!info.exists()||info.isSymLink()||seen.contains(canonical(path)))return;
        seen.insert(canonical(path));
        for(const auto& library:roots)if(within(path,library.value("path").toString()))throw Error(I18n::text("import.library_source"));
        if(info.fileName().startsWith('.'))return;
        if(info.isDir()) {
            if(within(base,path))throw Error(I18n::text("import.library_source"));
            const auto next=(parent.isEmpty()?QString():parent+'/')+info.fileName();
            if(owned&&!hasFolder(catalog,root,next)){catalog.createFolder(root,parent,info.fileName());dirs.append(next);}
            if(!owned&&!QFileInfo::exists(QDir(base).filePath(next))){if(!QDir().mkpath(QDir(base).filePath(next)))throw Error(I18n::text("bili.disk_error"));dirs.append(QDir(base).filePath(next));}
            for(const auto& child:QDir(path).entryInfoList(QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name))add(child.absoluteFilePath(),next);
            return;
        }
        if(mediaKind(info.suffix()).isEmpty())return;
        task.progress(I18n::text("import.moving").arg(info.fileName()));
        auto rel=available(catalog,root,(parent.isEmpty()?QString():parent+'/')+info.fileName());
        if(!owned) {const auto requested=rel;for(int n=2;QFileInfo::exists(QDir(base).filePath(rel));++n){const QFileInfo name(requested);rel=(name.path()=="."?QString():name.path()+'/')+name.completeBaseName()+QString(" (%1).").arg(n)+name.suffix();}}
        QJsonObject row;
        if(owned)row=catalog.ownFile(root,path,rel,{},{},true);
        else {
            const auto destination=QDir(base).filePath(rel);Detail::OriginalTransfer transfer(path,destination,true);
            try {row=ClipboardImages::indexExisting(catalog,destination,base,root,{},{},rel);}
            catch(...) {if(!catalog.query("SELECT 1 FROM assets WHERE root_id=? AND rel_path=?",{root,rel}).isEmpty())transfer.keep();throw;}
            const auto warning=transfer.complete();if(!warning.isEmpty())catalog.warn(warning);
            row["_source_renamed"]=transfer.usedRename();
        }
        files.append(QJsonObject{{"id",row.value("id")},{"path",catalog.pathFor(row)},{"size",row.value("size")},{"mtime_ns",row.value("mtime_ns")},{"original_path",info.absoluteFilePath()},{"source_renamed",row.value("_source_renamed")}});
    };
    for(const auto& path:sources) {try {add(path,folder);}catch(const std::exception& error){if(task.cancelled())break;const auto message=QString::fromUtf8(error.what());errors.append(QJsonObject{{"path",path},{"error",message}});catalog.warn(message);}}
    return {{"owned",owned},{"count",files.size()},{"files",files},{"directories",dirs},{"errors",errors},{"root_id",root},{"target",target}};
}
QJsonObject FileOperations::ownedUndoImport(const QJsonObject& result) {
    const auto root=result.value("root_id").toInteger();int removed=0,preserved=0;
    for(const auto& value:result.value("files").toArray()) {
        const auto entry=value.toObject(),row=catalog.asset(entry.value("id").toInteger());
        if(row.isEmpty()) continue;
        const auto path=catalog.pathFor(row);
        if(row.value("root_id").toInteger()!=root||path!=entry.value("path").toString()||!within(path,libraryPath(root)+"/images")) {++preserved;continue;}
        if(QFileInfo::exists(path)&&(QFileInfo(path).size()!=entry.value("size").toInteger()||modifiedNs(path)!=entry.value("mtime_ns").toInteger())) {++preserved;continue;}
        const auto original=entry.value("original_path").toString();
        if(!original.isEmpty()) {
            if(!Detail::restoreImportedOriginal(path,original)){++preserved;continue;}
        } else if(QFileInfo::exists(path)&&!QFile::remove(path)) throw Error(Foldera::I18n::text("ui.21abd02e7d17"));
        catalog.execute("DELETE FROM assets WHERE id=?",{row.value("id")});++removed;
    }
    for(const auto& dir:result.value("directories").toArray()) {
        const auto rel=dir.toString();
        if(catalog.query("SELECT 1 FROM assets WHERE root_id=? AND (rel_path=? OR rel_path>=? AND rel_path<?) LIMIT 1",{root,rel,rel+'/',rel+'0'}).isEmpty())
            catalog.execute("DELETE FROM folders WHERE root_id=? AND rel_path=?",{root,rel});
    }
    catalog.commit();return {{"removed",removed},{"preserved",preserved}};
}
QJsonObject FileOperations::ownedRenameFolder(qint64 root,const QString& relative,const QString& name) {
    validateFilename(name);topFolders({relative});if(!hasFolder(catalog,root,relative)) throw Error(Foldera::I18n::text("ui.d81a0bc3d2b2"));
    const auto parent=QFileInfo(relative).path(), next=(parent=="."?QString():parent+'/')+name;
    if(next==relative) return {{"count",0}};
    if(hasFolder(catalog,root,next)) throw Error(Foldera::I18n::text("ui.375dfb88abf6"));
    catalog.transaction([&]{remapFolder(root,relative,next);});
    return {{"count",1},{"root_id",root},{"old",relative},{"new",next}};
}
QJsonObject FileOperations::ownedMoveFolders(qint64 root,const QStringList& paths,const QString& target,const QJsonArray& given,bool commit) {
    auto pairs=given;const auto base=libraryPath(root);
    if(pairs.isEmpty()) {const auto parent=relativeTarget(base,target);if(!hasFolder(catalog,root,parent)) throw Error(Foldera::I18n::text("ui.58806ebe0251"));for(const auto& rel:topFolders(paths)) pairs.append(QJsonArray{rel,(parent.isEmpty()?QString():parent+'/')+QFileInfo(rel).fileName()});}
    QJsonArray actual;QSet<QString> reserved;
    for(const auto& value:pairs) {const auto pair=value.toArray();const auto old=pair[0].toString(),next=pair[1].toString();topFolders({old,next});if(old==next) continue;
        if(!hasFolder(catalog,root,old)||hasFolder(catalog,root,next)||under(next,old)||reserved.contains(next)) throw Error(Foldera::I18n::text("ui.9064c6f3fb28"));
        auto parent=QFileInfo(next).path();if(parent==".") parent.clear();if(!hasFolder(catalog,root,parent)) throw Error(Foldera::I18n::text("ui.58806ebe0251"));
        reserved.insert(next);actual.append(pair);
    }
    const auto apply=[&]{for(const auto& value:actual) {const auto pair=value.toArray();remapFolder(root,pair[0].toString(),pair[1].toString());}};
    if(commit)catalog.transaction(apply);else apply();
    return {{"pairs",actual},{"count",actual.size()}};
}
QJsonObject FileOperations::ownedDeleteFolders(qint64 root,const QStringList& paths) {
    const auto folders=topFolders(paths);QJsonArray removed;int assets=0;
    catalog.transaction([&]{
        const auto live=catalog.folderPaths(root);
        for(const auto& folder:folders) {
            validateLogicalPath(folder);if(!live.contains(folder))throw Error(Foldera::I18n::text("ui.2e100f67ae54"));
            QJsonObject saved;
            for(const auto& table:QStringList{"folders","folder_settings","folder_order"}) {
                QJsonArray entries;for(const auto& row:catalog.query("SELECT * FROM "+table+" WHERE root_id=?",{root}))if(under(row.value("rel_path").toString(),folder))entries.append(row);
                saved[table]=entries;
            }
            const auto group=QUuid::createUuid().toString(QUuid::Id128);
            catalog.execute("INSERT INTO folder_trash(id,root_id,rel_path,data) VALUES(?,?,?,?)",{group,root,folder,QString::fromUtf8(QJsonDocument(saved).toJson(QJsonDocument::Compact))});
            assets+=catalog.execute("UPDATE assets SET hidden=1,trash_group=? WHERE root_id=? AND hidden=0 AND rel_path>=? AND rel_path<?",{group,root,folder+'/',folder+'0'}).value("rowcount").toInt();
            for(const auto& table:QStringList{"folders","folder_settings","folder_order"})catalog.execute("DELETE FROM "+table+" WHERE root_id=? AND (rel_path=? OR (rel_path>=? AND rel_path<?))",{root,folder,folder+'/',folder+'0'});
            removed.append(folder);
        }
    });
    return {{"count",removed.size()},{"assets",assets},{"paths",removed},{"failed",QJsonArray()},{"silent_completion",true}};
}
QJsonObject FileOperations::restoreFolders(qint64 root,const QStringList& groups) {
    if(!catalog.managed(root))throw Error(Foldera::I18n::text("ui.e58d62c02b0e"));
    int count=0;QSet<QString> seen;
    catalog.transaction([&]{for(const auto& group:groups) {
        if(seen.contains(group))continue;seen.insert(group);
        const auto records=catalog.query("SELECT * FROM folder_trash WHERE root_id=? AND id=?",{root,group});if(records.isEmpty())throw Error(Foldera::I18n::text("ui.2e100f67ae54"));
        const auto record=records.first();const auto old=record.value("rel_path").toString();validateLogicalPath(old);
        const auto data=QJsonDocument::fromJson(record.value("data").toString().toUtf8()).object();
        auto next=old;int suffix=2;auto live=catalog.folderPaths(root);
        auto occupied=[&](const QString& path){for(const auto& candidate:live)if(candidate.compare(path,Qt::CaseInsensitive)==0)return true;return false;};
        while(occupied(next))next=old+QString(" (%1)").arg(suffix++);
        QStringList ancestors;auto parent=QFileInfo(next).path();while(parent!="."&&!parent.isEmpty()){ancestors.prepend(parent);parent=QFileInfo(parent).path();}
        for(const auto& ancestor:ancestors)catalog.execute("INSERT OR IGNORE INTO folders(root_id,rel_path) VALUES(?,?)",{root,ancestor});
        bool hasRoot=false;
        for(const auto& table:QStringList{"folders","folder_settings","folder_order"})for(const auto& value:data.value(table).toArray()) {
            const auto row=value.toObject();const auto path=row.value("rel_path").toString();validateLogicalPath(path);if(!under(path,old))throw Error(Foldera::I18n::text("error.invalid_recycled_folder"));
            const auto target=next+path.mid(old.size());
            if(table=="folders"){hasRoot|=path==old;catalog.execute("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{root,target});}
            else if(table=="folder_settings")catalog.execute("INSERT INTO folder_settings(root_id,rel_path,color,icon) VALUES(?,?,?,?)",{root,target,row.value("color"),row.value("icon").toString()});
            else catalog.execute("INSERT INTO folder_order(root_id,rel_path,position) VALUES(?,?,?)",{root,target,row.value("position")});
        }
        if(!hasRoot)throw Error(Foldera::I18n::text("error.invalid_recycled_folder_structure"));
        for(const auto& row:catalog.query("SELECT id,rel_path FROM assets WHERE root_id=? AND hidden=1 AND trash_group=?",{root,group})) {
            const auto path=row.value("rel_path").toString();if(!path.startsWith(old+'/'))throw Error(Foldera::I18n::text("error.invalid_recycled_asset"));
            const auto target=available(catalog,root,next+path.mid(old.size()),row.value("id").toInteger());
            catalog.execute("UPDATE assets SET rel_path=?,name=?,hidden=0,trash_group='' WHERE id=?",{target,QFileInfo(target).fileName(),row.value("id")});
            if(next!=old)catalog.execute("UPDATE OR REPLACE asset_order SET scope=?||substr(scope,?) WHERE root_id=? AND asset_id=? AND (scope=? OR (scope>=? AND scope<?))",{"folder:"+next,8+old.size(),root,row.value("id"),"folder:"+old,"folder:"+old+'/',"folder:"+old+'0'});
        }
        catalog.execute("DELETE FROM folder_trash WHERE root_id=? AND id=?",{root,group});++count;
    }});
    return {{"count",count}};
}
QJsonObject FileOperations::deleteRemovedItems(qint64 root,const QJsonArray& ids,const QStringList& groups) {
    auto selected=ids;QSet<QString> seen;
    for(const auto& group:groups) {
        if(seen.contains(group))continue;seen.insert(group);
        if(catalog.query("SELECT 1 FROM folder_trash WHERE root_id=? AND id=?",{root,group}).isEmpty())throw Error(Foldera::I18n::text("ui.2e100f67ae54"));
        for(const auto& row:catalog.query("SELECT id FROM assets WHERE root_id=? AND hidden=1 AND trash_group=?",{root,group}))if(!selected.contains(row.value("id")))selected.append(row.value("id"));
    }
    auto result=deleteRemovedAssets(root,selected);int folders=0;
    catalog.transaction([&]{for(const auto& group:seen)if(catalog.query("SELECT 1 FROM assets WHERE root_id=? AND trash_group=? LIMIT 1",{root,group}).isEmpty()){catalog.execute("DELETE FROM folder_trash WHERE root_id=? AND id=?",{root,group});++folders;}});
    result["folders"]=folders;return result;
}
}
