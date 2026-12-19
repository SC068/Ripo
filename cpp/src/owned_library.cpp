#include "ui_language.h"
#include "original_transfer.h"
#include "library.h"
#include "import_order.h"
#include "media_metadata.h"
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QSaveFile>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QDateTime>
#include <QtCore/QJsonDocument>
#include <QtCore/QUuid>
#include <QtGui/QImageReader>
#include <QtCore/QDataStream>
#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QRegularExpression>
#include <numeric>
#include <QtCore/QMutex>
#include <QtCore/QMutexLocker>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace Foldera {
namespace {
QString manifestIdentity(const QString& path) {
#ifdef Q_OS_WIN
    const auto native=QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    const auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(handle==INVALID_HANDLE_VALUE)throw Error(Foldera::I18n::text("ui.367f27ea1e3f"));
    BY_HANDLE_FILE_INFORMATION info{};const bool ok=GetFileInformationByHandle(handle,&info);CloseHandle(handle);
    if(!ok)throw Error(Foldera::I18n::text("ui.367f27ea1e3f"));
    return QString::number(info.dwVolumeSerialNumber)+':'+QString::number((quint64(info.nFileIndexHigh)<<32)|info.nFileIndexLow);
#else
    struct stat info{};if(::stat(QFile::encodeName(path).constData(),&info)!=0)throw Error(Foldera::I18n::text("ui.367f27ea1e3f"));
    return QString::number(quint64(info.st_dev))+':'+QString::number(quint64(info.st_ino));
#endif
}
void writeJson(const QString& path,const QJsonObject& object) {
    QSaveFile file(path);const auto bytes=QJsonDocument(object).toJson(QJsonDocument::Compact);
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())
        throw Error(Foldera::I18n::text("ui.7fee0703e1c1")+path+" · "+file.errorString());
}
QJsonArray asArray(const Rows& rows) {QJsonArray out;for(const auto& row:rows) out.append(row);return out;}
QString baseFor(const Catalog& catalog,qint64 root) {
    const auto rows=catalog.query("SELECT path FROM roots WHERE id=?",{root});
    if(rows.isEmpty()) throw Error(Foldera::I18n::text("ui.23d099c5f983"));return rows.first().value("path").toString();
}
}
void Catalog::verifyOwned(qint64 root,const QString& path) const {
    const auto rows=query("SELECT path,library_uid FROM roots WHERE id=?",{root});if(rows.isEmpty()) throw Error(Foldera::I18n::text("error.library_unavailable"));
    const auto base=path.isEmpty()?rows.first().value("path").toString():path;
    QFile file(base+"/library.json");if(!QFileInfo(base).isDir()||!file.open(QIODevice::ReadOnly)) throw Error(Foldera::I18n::text("ui.bb0926f988cc"));
    const auto manifest=QJsonDocument::fromJson(file.readAll()).object();auto expected=rows.first().value("library_uid").toString();
    if(expected.isEmpty()&&manifest.value("format")=="foldera-owned"&&manifest.value("version").toInt()==1&&!manifest.value("id").toString().isEmpty()) {
        bool anchored=false;for(const auto& asset:query("SELECT uid,storage_path FROM assets WHERE root_id=? AND uid<>'' LIMIT 64",{root})) {const auto storage=asset.value("storage_path").toString();if(storage.startsWith("images/"+asset.value("uid").toString())&&within(base+'/'+storage,base+"/images")&&QFileInfo(base+'/'+storage).isFile()){anchored=true;break;}QFile metadata(base+"/metadata/"+asset.value("uid").toString()+".json");if(metadata.open(QIODevice::ReadOnly)&&QJsonDocument::fromJson(metadata.readAll()).object().value("uid")==asset.value("uid")){anchored=true;break;}}
        if(!anchored&&canonical(base)==canonical(rows.first().value("path").toString())&&query("SELECT 1 FROM assets WHERE root_id=? LIMIT 1",{root}).isEmpty()) {
            anchored=true;
            for(const auto& table:QStringList{"folders","folder_settings","folder_order","collections"}) {
                const auto fields=table=="folders"?QStringList{"rel_path"}:table=="folder_settings"?QStringList{"rel_path","color"}:table=="folder_order"?QStringList{"rel_path","position"}:QStringList{"name","filters"};
                auto keys=[&](const QJsonArray& items){QSet<QByteArray> result;for(const auto& item:items){QJsonObject values;for(const auto& field:fields)values[field]=item.toObject().value(field);result.insert(QJsonDocument(values).toJson(QJsonDocument::Compact));}return result;};
                if(keys(manifest.value(table).toArray())!=keys(asArray(query("SELECT * FROM "+table+" WHERE "+(table=="collections"?"library_id":"root_id")+"=?",{root})))){anchored=false;break;}
            }
        }
        if(anchored){expected=manifest.value("id").toString();execute("UPDATE roots SET library_uid=? WHERE id=? AND library_uid=''",{expected,root});}
    }
    if(expected.isEmpty()||manifest.value("format")!="foldera-owned"||manifest.value("version").toInt()!=1||manifest.value("id").toString()!=expected) throw Error(Foldera::I18n::text("ui.7cdf93e655ea"));
}
bool Catalog::managed(qint64 root) const {
    const auto rows=query("SELECT managed FROM roots WHERE id=?",{root});
    return !rows.isEmpty()&&rows.first().value("managed").toInt()!=0;
}
void Catalog::syncOwned() const {
    if(syncing_) return;
    static QMutex writeMutex;QMutexLocker lock(&writeMutex);
    syncing_=true;
    try {
        QStringList failures;
        struct VerifiedLibrary {QString path,identity,manifest,fileIdentity; qint64 size,mtime;};
        QHash<qint64,VerifiedLibrary> verified;
        auto checkedBase=[&](qint64 root) {
            const auto roots=query("SELECT path,library_uid FROM roots WHERE id=?",{root});
            if(roots.isEmpty())throw Error(Foldera::I18n::text("error.library_unavailable"));
            const auto base=roots.first().value("path").toString(),identity=roots.first().value("library_uid").toString();
            const QFileInfo manifest(base+"/library.json");
            if(!manifest.isFile())throw Error(Foldera::I18n::text("ui.bb0926f988cc"));
            const auto path=manifest.canonicalFilePath(),fileIdentity=manifestIdentity(manifest.filePath());const auto mtime=modifiedNs(manifest.filePath()),size=manifest.size();
            const auto known=verified.constFind(root);
            // A large manifest need only be parsed again when its file or registered library changes.
            if(known==verified.cend()||known->path!=base||known->identity!=identity||known->manifest!=path||known->fileIdentity!=fileIdentity||known->mtime!=mtime||known->size!=size) {
                verifyOwned(root,base);verified.insert(root,{base,identity,path,fileIdentity,size,mtime});
            }
            return base;
        };
        int acknowledged=0;
        auto checkpoint=[&]{if(++acknowledged%64==0)databaseCall({{"action","commit"}});};
        for(const auto& tombstone:query("SELECT t.* FROM owned_tombstones t JOIN roots r ON r.id=t.root_id WHERE r.managed=1")) {try {
            const auto root=tombstone.value("root_id").toInteger();const auto uid=tombstone.value("uid").toString();const auto base=checkedBase(root);
            if(!QRegularExpression("^[0-9a-f]{32}$").match(uid).hasMatch())throw Error(Foldera::I18n::text("error.invalid_tombstone_uid"));
            const auto path=base+"/metadata/"+uid+".json";
            if(!within(path,base))throw Error(Foldera::I18n::text("error.invalid_metadata_directory"));
            if(QFileInfo::exists(path)&&!QFile::remove(path))throw Error(Foldera::I18n::text("error.cannot_remove_old_metadata"));
            const auto cover=base+"/metadata/"+uid+".cover.webp";
            if(within(cover,base)&&QFileInfo::exists(cover))QFile::remove(cover);
            execute("DELETE FROM owned_tombstones WHERE root_id=? AND uid=?",{root,uid});checkpoint();
        }catch(const std::exception& e){if(!failures.contains(QString::fromUtf8(e.what())))failures.append(QString::fromUtf8(e.what()));}}
        // Dirty IDs are durable in SQLite; a failed JSON write is retried next commit/startup.
        const auto dirty=query("SELECT d.* FROM owned_dirty d JOIN roots r ON r.id=d.root_id WHERE r.managed=1");
        for(const auto& entry:dirty) {try {
            const auto uid=entry.value("uid").toString();
            if(uid.size()!=32 || uid.contains('/') || uid.contains('\\')) throw Error(Foldera::I18n::text("error.invalid_asset_uid"));
            const auto base=checkedBase(entry.value("root_id").toInteger());
            if(!within(base+"/metadata",base)||!within(base+"/.cache",base)) throw Error(Foldera::I18n::text("error.invalid_library_storage_path"));
            if(!QDir().mkpath(base+"/metadata")) throw Error(Foldera::I18n::text("error.metadata_directory_unavailable"));
            const auto path=base+"/metadata/"+uid+".json";
            if(!QDir().mkpath(base+"/.cache")) throw Error(Foldera::I18n::text("error.cannot_create_layout_cache"));
            QFile layout(base+"/.cache/layout.bin");
            if(!layout.open(QIODevice::WriteOnly|QIODevice::Append)) throw Error(Foldera::I18n::text("error.cannot_update_layout_index"));
            if(layout.size()==0) layout.write("FLAYOUT2",8);
            if(layout.size()>=8&&(layout.size()-8)%12) layout.resize(8+((layout.size()-8)/12)*12);

            auto row=asset(entry.value("asset_id").toInteger());
            if(row.value("uid")!=uid||row.value("root_id")!=entry.value("root_id"))row={};
            if(row.isEmpty()) {if(QFileInfo::exists(path)&&!QFile::remove(path)) throw Error(Foldera::I18n::text("error.cannot_remove_old_metadata"));}
            else {row.remove("root_path");row.remove("root_name");writeJson(path,row);}
            QDataStream binary(&layout);binary.setByteOrder(QDataStream::LittleEndian);
            const auto id=entry.value("asset_id").toInteger();
            auto w=qMax(0,row.value("width").toInt()),h=qMax(0,row.value("height").toInt());
            const auto divisor=std::gcd(w,h);if(divisor>0) {w/=divisor;h/=divisor;}
            if(qMax(w,h)>65535) {const double scale=65535.0/qMax(w,h);w=qMax(1,qRound(w*scale));h=qMax(1,qRound(h*scale));}
            binary<<qint64(row.isEmpty()?-id:id)<<quint16(w)<<quint16(h);
            if(binary.status()!=QDataStream::Ok||!layout.flush()) throw Error(Foldera::I18n::text("error.cannot_save_layout_index"));
            layout.close();
            execute("DELETE FROM owned_dirty WHERE asset_id=? AND uid=? AND revision=?",{entry.value("asset_id"),uid,entry.value("revision")});checkpoint();
        }catch(const std::exception& e){if(!failures.contains(QString::fromUtf8(e.what())))failures.append(QString::fromUtf8(e.what()));}}
        for(const auto& entry:query("SELECT d.root_id,d.revision FROM owned_library_dirty d JOIN roots r ON r.id=d.root_id WHERE r.managed=1")) {try {
            const auto id=entry.value("root_id").toInteger(); const auto base=checkedBase(id);
            QFile input(base+"/library.json");QJsonObject manifest;
            if(!input.open(QIODevice::ReadOnly))throw Error(Foldera::I18n::text("error.cannot_read_library_manifest"));manifest=QJsonDocument::fromJson(input.readAll()).object();input.close();
            if(manifest.value("id")!=query("SELECT library_uid FROM roots WHERE id=?",{id}).first().value("library_uid"))throw Error(Foldera::I18n::text("error.library_identity_changed"));
            manifest["format"]="foldera-owned";manifest["version"]=1;

            manifest["name"]=QFileInfo(base).fileName();
            for(const auto& table:QStringList{"folders","folder_settings","folder_order"})
                manifest[table]=asArray(query("SELECT * FROM "+table+" WHERE root_id=?",{id}));
            manifest["asset_order"]=asArray(query("SELECT o.scope,a.uid,a.rel_path,o.position FROM asset_order o JOIN assets a ON a.id=o.asset_id WHERE o.root_id=? ORDER BY o.scope,o.position",{id}));
            manifest["collections"]=asArray(query("SELECT * FROM collections WHERE library_id=?",{id}));
            manifest["folder_trash"]=asArray(query("SELECT id,rel_path,data FROM folder_trash WHERE root_id=?",{id}));
            writeJson(base+"/library.json",manifest);
            execute("DELETE FROM owned_library_dirty WHERE root_id=? AND revision=?",{id,entry.value("revision")});
        }catch(const std::exception& e){if(!failures.contains(QString::fromUtf8(e.what())))failures.append(QString::fromUtf8(e.what()));}}
        databaseCall({{"action","commit"}});
        // Compact an oversized append journal after normal writes. The cache is disposable.
        QSet<qint64> touched;for(const auto& item:dirty) touched.insert(item.value("root_id").toInteger());
        for(const auto id:touched) {
            try{verifyOwned(id);}catch(const std::exception&){continue;}
            if(!within(baseFor(*this,id)+"/.cache",baseFor(*this,id)))continue;
            const auto path=baseFor(*this,id)+"/.cache/layout.bin";
            if(QFileInfo(path).size()<1024*1024) continue;
            const auto count=query("SELECT COUNT(*) n FROM assets WHERE root_id=?",{id}).first().value("n").toInteger();
            if(QFileInfo(path).size()<=8+12*(count*3+4096)) continue;
            QFile input(path);if(!input.open(QIODevice::ReadOnly)||input.read(8)!="FLAYOUT2") continue;
            QDataStream reader(&input);reader.setByteOrder(QDataStream::LittleEndian);QHash<qint64,QPair<quint16,quint16>> ratios;
            while(input.bytesAvailable()>=12) {qint64 asset;quint16 w,h;reader>>asset>>w>>h;if(asset<0) ratios.remove(-asset);else ratios[asset]={w,h};}
            input.close();QSaveFile output(path);if(!output.open(QIODevice::WriteOnly)) continue;
            output.write("FLAYOUT2",8);QDataStream writer(&output);writer.setByteOrder(QDataStream::LittleEndian);
            for(auto i=ratios.cbegin();i!=ratios.cend();++i) writer<<qint64(i.key())<<i.value().first<<i.value().second;
            output.commit();
        }
        syncing_=false;if(!failures.isEmpty())throw Error(failures.join('\n'));
    } catch(...) {databaseCall({{"action","rollback"}});syncing_=false;throw;}
}
QString Catalog::createFolder(qint64 root,const QString& parent,const QString& name) {
    validateFilename(name);
    const auto rel=parent.isEmpty()?name:parent+'/'+name;
    const auto base=baseFor(*this,root);
    if(!within(QDir(base).filePath(rel),base)) throw Error(Foldera::I18n::text("error.invalid_folder"));
    if(folderPaths(root).contains(rel)) throw Error(Foldera::I18n::text("ui.375dfb88abf6"));
    if(!managed(root)&&!QDir().mkdir(QDir(base).filePath(rel))) throw Error(Foldera::I18n::text("ui.0cca7dcaa56e"));
    transaction([&]{execute("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",{root,rel});});
    return rel;
}
QJsonObject Catalog::ownFile(qint64 root,const QString& path,const QString& logical,const QString& source,const QString& note,bool moveOriginal) {
    const auto base=baseFor(*this,root);
    if(!managed(root)) throw Error(Foldera::I18n::text("error.library_is_not_managed"));
    verifyOwned(root);
    auto clean=QDir::cleanPath(QDir::fromNativeSeparators(logical));
    validateLogicalPath(clean);
    if(!within(base+"/images",base)||!within(base+"/metadata",base)) throw Error(Foldera::I18n::text("error.invalid_library_storage_path"));
    if(clean=="." || QDir::isAbsolutePath(clean) || clean.startsWith("../")) throw Error(Foldera::I18n::text("error.invalid_logical_path"));
    const auto requested=clean;int suffix=2;
    while(!query("SELECT 1 FROM assets WHERE root_id=? AND rel_path=?",{root,clean}).isEmpty()) {
        const QFileInfo info(requested);const auto parent=info.path()=="."?QString():info.path()+'/';
        clean=parent+info.completeBaseName()+QString(" (%1)").arg(suffix++)+(info.suffix().isEmpty()?QString():'.'+info.suffix());
    }
    const auto uid=QUuid::createUuid().toString(QUuid::Id128);
    const auto ext=QFileInfo(path).suffix().toLower();
    if(mediaKind(ext).isEmpty()) throw Error(I18n::text("error.image_files_only"));
    const auto storage="images/"+uid+(ext.isEmpty()?QString():'.'+ext);
    if(!QDir().mkpath(base+"/images")||!QDir().mkpath(base+"/metadata")) throw Error(Foldera::I18n::text("error.cannot_create_owned_storage"));
    const auto destination=QDir(base).filePath(storage);
    Detail::OriginalTransfer transfer(path,destination,moveOriginal);
    try {
    const auto size=QFileInfo(destination).size();
    const auto mtime=modifiedNs(destination);
    const auto kind=mediaKind(ext);
    QImageReader reader(destination);const auto dimensions=reader.size();
        execute("INSERT INTO assets(root_id,rel_path,name,ext,kind,size,mtime_ns,added,width,height,uid,storage_path,source,note) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
            {root,clean,QFileInfo(clean).fileName(),ext,kind,size,mtime,QDateTime::currentMSecsSinceEpoch()/1000.0,qMax(0,dimensions.width()),qMax(0,dimensions.height()),uid,storage,source,note});
        const auto id=query("SELECT id FROM assets WHERE uid=?",{uid}).first().value("id");
        auto parent=QFileInfo(clean).path();
        while(parent!="."&&!parent.isEmpty()) {execute("INSERT OR IGNORE INTO folders(root_id,rel_path) VALUES(?,?)",{root,parent});parent=QFileInfo(parent).path();}
        Detail::prependImportedAsset([&](const QString& sql,const QJsonArray& args){execute(sql,args);},root,id.toInteger(),clean);
        commit();
        const auto warning=transfer.complete();if(!warning.isEmpty())warn(warning);
        auto imported=asset(id.toInteger());imported["_source_renamed"]=transfer.usedRename();return imported;
    } catch(...) {
        rollback();
        if(!query("SELECT 1 FROM assets WHERE uid=?",{uid}).isEmpty())transfer.keep();
        else if(!transfer.rollback())warn(I18n::text("import.recovery").arg(destination));
        throw;
    }
}
void Catalog::restoreOwned(qint64 root) {
    const auto base=baseFor(*this,root);
    QFile file(base+"/library.json");if(!file.open(QIODevice::ReadOnly)) throw Error(Foldera::I18n::text("error.cannot_read_library_manifest"));
    const auto manifest=QJsonDocument::fromJson(file.readAll()).object();file.close();
    if(manifest.value("format")!="foldera-owned"||manifest.value("version").toInt()!=1||manifest.value("id").toString().isEmpty()) throw Error(Foldera::I18n::text("error.unsupported_library_format"));
    transaction([&] {
        // Legacy scans may have indexed the physical storage. The manifest and UID
        // sidecars are authoritative on promotion; remove index entries only.
        if(!managed(root)) {
            execute("DELETE FROM assets WHERE root_id=? AND uid=''",{root});
            for(const auto& table:QStringList{"folders","folder_settings","folder_order","folder_trash"})
                execute("DELETE FROM "+table+" WHERE root_id=?",{root});
            execute("DELETE FROM collections WHERE library_id=?",{root});
        }
        execute("UPDATE roots SET managed=1,library_uid=? WHERE id=?",{manifest.value("id"),root});
        for(const auto& table:QStringList{"folders","folder_settings","folder_order"}) for(const auto& value:manifest.value(table).toArray()) {
            const auto row=value.toObject();validateLogicalPath(row.value("rel_path").toString());
            if(table=="folders") execute("INSERT OR IGNORE INTO folders VALUES(?,?)",{root,row.value("rel_path")});
            else if(table=="folder_settings") execute("INSERT OR REPLACE INTO folder_settings(root_id,rel_path,color,icon) VALUES(?,?,?,?)",{root,row.value("rel_path"),row.value("color"),row.value("icon").toString()});
            else execute("INSERT OR REPLACE INTO folder_order VALUES(?,?,?)",{root,row.value("rel_path"),row.value("position")});
        }
        for(const auto& value:manifest.value("folder_trash").toArray()) {
            const auto row=value.toObject();const auto group=row.value("id").toString(),path=row.value("rel_path").toString();validateLogicalPath(path);
            if(!QRegularExpression("^[0-9a-f]{32}$").match(group).hasMatch())throw Error(Foldera::I18n::text("error.invalid_recycled_folder_identity"));
            const auto data=QJsonDocument::fromJson(row.value("data").toString().toUtf8()).object();bool hasRoot=false;
            for(const auto& table:QStringList{"folders","folder_settings","folder_order"})for(const auto& entry:data.value(table).toArray()){const auto rel=entry.toObject().value("rel_path").toString();validateLogicalPath(rel);if(rel!=path&&!rel.startsWith(path+'/'))throw Error(Foldera::I18n::text("error.invalid_recycled_folder_path"));if(table=="folders"&&rel==path)hasRoot=true;}
            if(!hasRoot)throw Error(Foldera::I18n::text("error.invalid_recycled_folder_structure"));
            execute("INSERT INTO folder_trash(id,root_id,rel_path,data) VALUES(?,?,?,?)",{group,root,path,row.value("data")});
        }
        QDirIterator items(base+"/metadata",QStringList{"*.json"},QDir::Files);
        while(items.hasNext()) {
            QFile input(items.next());if(!input.open(QIODevice::ReadOnly)) throw Error(Foldera::I18n::text("error.cannot_read_asset_metadata"));
            const auto row=QJsonDocument::fromJson(input.readAll()).object();
            const auto uid=row.value("uid").toString(),storage=row.value("storage_path").toString();
            validateLogicalPath(row.value("rel_path").toString());
            if(QFileInfo(row.value("rel_path").toString()).fileName()!=row.value("name").toString()) throw Error(Foldera::I18n::text("error.invalid_asset_metadata_name"));
            validateLogicalPath(storage);const auto ext=row.value("ext").toString();
            if(QFileInfo(storage).path()!="images"||storage!="images/"+uid+(ext.isEmpty()?QString():'.'+ext)||!QRegularExpression("^[0-9a-f]{32}$").match(uid).hasMatch()||!storage.startsWith("images/"+uid)||storage.contains("..")||storage.contains('\\')||!within(base+'/'+storage,base+"/images")) throw Error(Foldera::I18n::text("error.invalid_asset_metadata_path"));
            if(!query("SELECT 1 FROM assets WHERE root_id=? AND uid=? AND uid<>''",{root,uid}).isEmpty()) continue;
            const QStringList fields{"rel_path","name","ext","kind","size","mtime_ns","added","width","height","red","green","blue","thumb","fingerprint","rating","favorite","note","source","hidden","missing","uid","storage_path","trash_group"};
            QStringList marks;QJsonArray values{root};for(const auto& field:fields) {marks<<"?";values.append(field=="kind"?QJsonValue(mediaKind(row.value("ext").toString())):field=="trash_group"?QJsonValue(row.value(field).toString()):row.value(field));}
            const auto id=execute("INSERT INTO assets(root_id,"+fields.join(',')+") VALUES(?,"+marks.join(',')+")",values).value("lastrowid");
            execute("UPDATE assets SET palette=? WHERE id=?",{QString::fromUtf8(QJsonDocument(row.value("palette").toArray()).toJson(QJsonDocument::Compact)),id});
            execute("UPDATE assets SET screenshot=? WHERE id=?",{row.value("screenshot").toInt(),id});
            if(row.value("ai_score").isDouble()) execute("UPDATE assets SET ai_score=?,ai_model=?,ai_mtime_ns=?,ai_size=? WHERE id=?",{row.value("ai_score"),row.value("ai_model"),row.value("ai_mtime_ns"),row.value("ai_size"),id});
            setTags(id.toInteger(),row.value("tags").toArray());
        }
        execute("UPDATE assets SET trash_group='' WHERE root_id=? AND trash_group<>'' AND (hidden=0 OR NOT EXISTS(SELECT 1 FROM folder_trash f WHERE f.root_id=assets.root_id AND f.id=assets.trash_group))",{root});
        // Iterate manifest entries first and use one indexed identity lookup each.
        // The former OR join scanned the entire manifest for every library asset.
        const auto order=QString::fromUtf8(QJsonDocument(manifest.value("asset_order").toArray()).toJson(QJsonDocument::Compact));
        execute("INSERT OR REPLACE INTO asset_order(root_id,scope,asset_id,position) "
            "SELECT ?,json_extract(j.value,'$.scope'),a.id,json_extract(j.value,'$.position') "
            "FROM json_each(?) j CROSS JOIN assets a ON a.uid=json_extract(j.value,'$.uid') AND a.uid<>'' AND a.root_id=? "
            "UNION ALL SELECT ?,json_extract(j.value,'$.scope'),a.id,json_extract(j.value,'$.position') "
            "FROM json_each(?) j CROSS JOIN assets a ON a.root_id=? AND a.rel_path=json_extract(j.value,'$.rel_path') AND a.uid=''",
            {root,order,root,root,order,root});
        for(const auto& value:manifest.value("collections").toArray()) {const auto row=value.toObject();execute("INSERT INTO collections(name,filters,library_id) VALUES(?,?,?)",{row.value("name"),row.value("filters"),root});}
    });
}
Rows Catalog::basicAssets(const QJsonObject& filters) const {
    const auto root=filters.value("root_id").toInteger();
    const auto base=baseFor(*this,root),path=base+"/.cache/layout.bin";
    struct Index {qint64 position=0;QHash<qint64,QSize> sizes;};
    static thread_local QHash<QString,Index> indexes;
    auto& index=indexes[path];
    QFile file(path);
    if(file.open(QIODevice::ReadOnly)) {
        if(file.size()<index.position) {index.position=0;index.sizes.clear();}
        if(index.position==0) {
            const auto header=file.read(8);
            if(header!="FLAYOUT1"&&header!="FLAYOUT2") {index.sizes.clear();index.position=0;}
            else index.position=8;
        }
        if(index.position>=8) {
            file.seek(index.position);QDataStream binary(&file);binary.setByteOrder(QDataStream::LittleEndian);
            while(file.bytesAvailable()>=12) {
                qint64 id;quint16 w,h;binary>>id>>w>>h;
                if(id<0) index.sizes.remove(-id);else index.sizes[id]=QSize(w,h);
            }
            index.position=file.pos();
        }
    }
    if(index.position==0) {
        // Recover a disposable layout cache from the indexed catalog, never original files.
        for(const auto& row:query("SELECT id,width,height FROM assets WHERE root_id=?",{root}))
            index.sizes[row.value("id").toInteger()]=QSize(row.value("width").toInt(),row.value("height").toInt());
        bool writable=false;if(!isReadOnly())try {verifyOwned(root);writable=within(base+"/.cache",base)&&QDir().mkpath(base+"/.cache");}catch(const std::exception&) {}
        QSaveFile output(path);
        if(writable&&output.open(QIODevice::WriteOnly)) {
            output.write("FLAYOUT2",8);QDataStream binary(&output);binary.setByteOrder(QDataStream::LittleEndian);
            for(auto i=index.sizes.cbegin();i!=index.sizes.cend();++i) {
                auto w=qMax(0,i.value().width()),h=qMax(0,i.value().height());const auto d=std::gcd(w,h);if(d) {w/=d;h/=d;}
                if(qMax(w,h)>65535) {const double scale=65535.0/qMax(w,h);w=qMax(1,qRound(w*scale));h=qMax(1,qRound(h*scale));}
                binary<<qint64(i.key())<<quint16(w)<<quint16(h);
            }
            if(output.commit()) index.position=8+12*index.sizes.size();
        }
    }
    auto f=filters;f["_ids_only"]=true;Rows rows=assets(f);
    for(auto& row:rows) {
        const auto size=index.sizes.value(row.value("id").toInteger());
        row["width"]=qMax(0,size.width());row["height"]=qMax(0,size.height());
        row["_basic"]=true;row["root_id"]=root;
    }
    return rows;
}

}
