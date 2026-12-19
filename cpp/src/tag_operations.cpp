#include "ui_language.h"
#include "library.h"
#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonDocument>
#include <QtCore/QSet>
#include <QtCore/QRegularExpression>

namespace Foldera {
namespace {
QString json(const QJsonArray& values) {return QString::fromUtf8(QJsonDocument(values).toJson(QJsonDocument::Compact));}
QJsonArray array(const Rows& rows) {QJsonArray result;for(const auto& row:rows) result.append(row);return result;}
QString linkKey(const QJsonObject& row) {return QString::number(row.value("id").toInteger())+'/'+QString::number(row.value("tag_id").toInteger());}
QJsonObject difference(const Rows& before,const Rows& after) {
    QSet<QString> oldKeys,newKeys;for(const auto& row:before) oldKeys.insert(linkKey(row));for(const auto& row:after) newKeys.insert(linkKey(row));
    QJsonArray added,removed;for(const auto& row:before) if(!newKeys.contains(linkKey(row))) removed.append(row);for(const auto& row:after) if(!oldKeys.contains(linkKey(row))) added.append(row);
    return {{"added",added},{"removed",removed}};
}
Rows links(Catalog& catalog,qint64 root,const QJsonArray& ids) {
    return catalog.query("SELECT a.id,a.uid,a.instance_id,t.id tag_id,t.name FROM assets a JOIN json_each(?) j ON a.id=j.value JOIN asset_tags at ON at.asset_id=a.id JOIN tags t ON t.id=at.tag_id WHERE a.root_id=? ORDER BY a.id,t.id",{json(ids),root});
}
void lockTags(Catalog& catalog,qint64 root) {
    if(!root) throw Error(Foldera::I18n::text("ui.d59e4fab6914"));
    // Acquire the SQLite write transaction before reading the approved relations.
    catalog.execute("UPDATE roots SET name=name WHERE id=? AND 0",{root});
}
}
QJsonArray validateTagMergeGroups(const QJsonArray& tags,const QJsonArray& groups) {
    const auto invalid=[] {return Error(Foldera::I18n::text("ui.3611cf3325be"));};
    QHash<qint64,QString> names;
    for(const auto& value:tags) {
        const auto tag=value.toObject();const auto id=tag.value("id").toInteger();
        if(id<=0||names.contains(id)||tag.value("name").toString().isEmpty()) throw invalid();
        names.insert(id,tag.value("name").toString());
    }
    if(names.size()<2||groups.isEmpty()||groups.size()>names.size()) throw invalid();
    QSet<qint64> used;QSet<QString> targets;QJsonArray result;
    for(const auto& value:groups) {
        if(!value.isObject()) throw invalid();const auto group=value.toObject();
        const auto sources=group.value("source_ids").toArray();const auto name=group.value("name").toString().trimmed();const auto reason=group.value("reason").toString().trimmed();
        if(sources.isEmpty()||name.isEmpty()||name.size()>80||name.contains(QRegularExpression("[\\x00-\\x1f\\x7f]"))||reason.size()>600||targets.contains(name.toCaseFolded())) throw invalid();
        targets.insert(name.toCaseFolded());
        for(const auto& source:sources) {
            const auto id=source.toInteger();
            if(!source.isDouble()||source.toDouble()!=double(id)||!names.contains(id)||used.contains(id)) throw invalid();
            used.insert(id);
        }
        // An unmerged tag is preserved verbatim; naming freedom applies to merged groups.
        if(sources.size()==1&&name!=names.value(sources.first().toInteger())) throw invalid();
        result.append(QJsonObject{{"source_ids",sources},{"name",name},{"reason",reason}});
    }
    if(used.size()!=names.size()) throw invalid();
    // A group's destination must not consume a tag belonging to another group.
    for(const auto& value:result) {
        const auto group=value.toObject();const auto sources=group.value("source_ids").toArray();
        for(auto it=names.cbegin();it!=names.cend();++it) if(it.value().compare(group.value("name").toString(),Qt::CaseInsensitive)==0&&!sources.contains(it.key())) throw invalid();
    }
    return result;
}
QJsonObject Catalog::tagReferences(qint64 root,const QJsonArray& tagIds) const {
    if(!root) throw Error(Foldera::I18n::text("ui.d59e4fab6914"));
    const auto rows=query("SELECT a.id,a.uid,a.instance_id,a.kind,a.hidden,t.id tag_id,t.name FROM tags t JOIN json_each(?) j ON t.id=j.value JOIN asset_tags at ON at.tag_id=t.id JOIN assets a ON a.id=at.asset_id WHERE a.root_id=? ORDER BY a.id,t.id",{json(tagIds),root});
    QJsonArray tags;QSet<qint64> seenTags,seenAssets;int images=0,others=0,removed=0;
    for(const auto& row:rows) {
        const auto tag=row.value("tag_id").toInteger(),id=row.value("id").toInteger();
        if(!seenTags.contains(tag)) {seenTags.insert(tag);tags.append(QJsonObject{{"id",tag},{"name",row.value("name")}});}
        if(seenAssets.contains(id)) continue;seenAssets.insert(id);
        if(row.value("kind")=="image") ++images;else ++others;
        if(row.value("hidden").toInt()) ++removed;
    }
    const auto fingerprint=QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(array(rows)).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex());
    return {{"tags",tags},{"images",images},{"others",others},{"assets",seenAssets.size()},{"removed",removed},{"links",rows.size()},{"fingerprint",fingerprint}};
}
void Catalog::commitTagChange(QJsonObject& delta) const {
    databaseCall({{"action","commit"}});
    try {syncOwned();}catch(const std::exception& error) {delta["warning"]=Foldera::I18n::text("ui.174b694ad420")+QString::fromUtf8(error.what());}
}
QJsonObject Catalog::changeAssetTags(qint64 root,const QJsonArray& ids,const QJsonArray& names,const QString& mode) {
    QJsonObject delta;
    try {
        lockTags(*this,root);
        const auto owned=query("SELECT id FROM assets WHERE root_id=? AND id IN (SELECT value FROM json_each(?))",{root,json(ids)});
        QJsonArray selected;for(const auto& row:owned) selected.append(row.value("id"));
        const auto before=links(*this,root,selected);
        setTags(selected,names,mode,false);
        delta=difference(before,links(*this,root,selected));
        commitTagChange(delta);
    } catch(...) {rollback();throw;}
    return delta;
}
QJsonObject Catalog::deleteLibraryTags(qint64 root,const QJsonArray& tagIds,const QString& fingerprint) {
    QJsonObject delta;
    try {
        lockTags(*this,root);
        const auto references=tagReferences(root,tagIds);
        if(references.value("fingerprint").toString()!=fingerprint) {rollback();return {{"referencesChanged",references}};}
        const auto removed=query("SELECT a.id,a.uid,a.instance_id,t.id tag_id,t.name FROM tags t JOIN json_each(?) j ON t.id=j.value JOIN asset_tags at ON at.tag_id=t.id JOIN assets a ON a.id=at.asset_id WHERE a.root_id=? ORDER BY a.id,t.id",{json(tagIds),root});
        execute("DELETE FROM asset_tags WHERE tag_id IN (SELECT value FROM json_each(?)) AND asset_id IN (SELECT id FROM assets WHERE root_id=?)",{json(tagIds),root});
        delta={{"added",QJsonArray()},{"removed",array(removed)}};
        commitTagChange(delta);
    }catch(...) {rollback();throw;}
    return delta;
}
QJsonObject Catalog::renameLibraryTag(qint64 root,qint64 tagId,const QString& rawName) {
    const auto name=rawName.trimmed();if(name.isEmpty()||name.size()>80) throw Error(Foldera::I18n::text("ui.b5ec54fcd414"));
    QJsonObject delta;
    try {
        lockTags(*this,root);
        const auto old=query("SELECT t.name FROM tags t JOIN asset_tags at ON at.tag_id=t.id JOIN assets a ON a.id=at.asset_id WHERE a.root_id=? AND t.id=? LIMIT 1",{root,tagId});
        if(old.isEmpty()) throw Error(Foldera::I18n::text("ui.2dd59be271e4"));
        if(old.first().value("name").toString().compare(name,Qt::CaseInsensitive)==0) {rollback();return {};}
        if(!query("SELECT 1 FROM tags t JOIN asset_tags at ON at.tag_id=t.id JOIN assets a ON a.id=at.asset_id WHERE a.root_id=? AND t.name=? COLLATE NOCASE LIMIT 1",{root,name}).isEmpty()) throw Error(Foldera::I18n::text("ui.d4d88c40127f"));
        const auto before=query("SELECT a.id,a.uid,a.instance_id,t.id tag_id,t.name FROM assets a JOIN asset_tags at ON at.asset_id=a.id JOIN tags t ON t.id=at.tag_id WHERE a.root_id=? AND t.id=? ORDER BY a.id",{root,tagId});
        execute("INSERT OR IGNORE INTO tags(name) VALUES(?)",{name});
        const auto target=query("SELECT id,name FROM tags WHERE name=? COLLATE NOCASE",{name}).first();
        execute("INSERT OR IGNORE INTO asset_tags(asset_id,tag_id) SELECT a.id,? FROM assets a JOIN asset_tags at ON at.asset_id=a.id WHERE a.root_id=? AND at.tag_id=?",{target.value("id"),root,tagId});
        execute("DELETE FROM asset_tags WHERE tag_id=? AND asset_id IN (SELECT id FROM assets WHERE root_id=?)",{tagId,root});
        QJsonArray after;for(auto row:before) {row["tag_id"]=target.value("id");row["name"]=target.value("name");after.append(row);}
        delta={{"removed",array(before)},{"added",after},{"tag",target}};
        commitTagChange(delta);
    }catch(...) {rollback();throw;}
    return delta;
}
QJsonObject Catalog::applyTagDelta(qint64 root,const QJsonObject& delta,bool reverse) {
    const auto add=delta.value(reverse?"removed":"added").toArray(),remove=delta.value(reverse?"added":"removed").toArray();
    QJsonObject result;
    try {
        lockTags(*this,root);
        execute("DELETE FROM asset_tags WHERE (asset_id,tag_id) IN (SELECT a.id,t.id FROM json_each(?) j JOIN assets a ON a.id=json_extract(j.value,'$.id') AND a.uid=json_extract(j.value,'$.uid') AND a.instance_id=json_extract(j.value,'$.instance_id') JOIN tags t ON t.name=json_extract(j.value,'$.name') COLLATE NOCASE WHERE a.root_id=?)",{json(remove),root});
        execute("INSERT OR IGNORE INTO tags(name) SELECT json_extract(value,'$.name') FROM json_each(?)",{json(add)});
        execute("INSERT OR IGNORE INTO asset_tags(asset_id,tag_id) SELECT a.id,t.id FROM json_each(?) j JOIN assets a ON a.id=json_extract(j.value,'$.id') AND a.uid=json_extract(j.value,'$.uid') AND a.instance_id=json_extract(j.value,'$.instance_id') JOIN tags t ON t.name=json_extract(j.value,'$.name') COLLATE NOCASE WHERE a.root_id=?",{json(add),root});
        commitTagChange(result);
    }catch(...) {rollback();throw;}
    return result;
}
QJsonObject Catalog::mergeLibraryTags(qint64 root,const QJsonArray& groups,const QString& fingerprint) {
    QJsonObject delta;
    try {
        lockTags(*this,root);
        QJsonArray selected;for(const auto& value:groups) for(const auto& id:value.toObject().value("source_ids").toArray()) selected.append(id);
        const auto references=tagReferences(root,selected);
        if(fingerprint.isEmpty()||references.value("fingerprint").toString()!=fingerprint) {rollback();return {{"referencesChanged",references}};}
        const auto checked=validateTagMergeGroups(references.value("tags").toArray(),groups);
        const auto assets=query("SELECT DISTINCT a.id FROM assets a JOIN asset_tags at ON at.asset_id=a.id JOIN json_each(?) j ON at.tag_id=j.value WHERE a.root_id=?",{json(selected),root});
        QJsonArray ids;for(const auto& asset:assets) ids.append(asset.value("id"));const auto before=links(*this,root,ids);QJsonArray mapping;
        for(const auto& value:checked) {
            const auto group=value.toObject();const auto sources=group.value("source_ids").toArray();if(sources.size()<2) continue;
            const auto name=group.value("name").toString();execute("INSERT OR IGNORE INTO tags(name) VALUES(?)",{name});
            const auto target=query("SELECT id,name FROM tags WHERE name=? COLLATE NOCASE",{name}).first();
            execute("INSERT OR IGNORE INTO asset_tags(asset_id,tag_id) SELECT DISTINCT a.id,? FROM assets a JOIN asset_tags at ON at.asset_id=a.id JOIN json_each(?) j ON at.tag_id=j.value WHERE a.root_id=?",{target.value("id"),json(sources),root});
            execute("DELETE FROM asset_tags WHERE tag_id IN (SELECT value FROM json_each(?)) AND tag_id<>? AND asset_id IN (SELECT id FROM assets WHERE root_id=?)",{json(sources),target.value("id"),root});
            for(const auto& source:references.value("tags").toArray()) if(sources.contains(source.toObject().value("id"))) mapping.append(QJsonObject{{"source",source},{"target",target}});
        }
        delta=difference(before,links(*this,root,ids));delta["mapping"]=mapping;delta["remaining"]=checked.size();delta["assets"]=ids.size();
        commitTagChange(delta);
    }catch(...) {rollback();throw;}
    return delta;
}
}
