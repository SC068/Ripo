#include "ui_language.h"
#include "library.h"
#include <QtCore/QDir>
#include <QtCore/QJsonDocument>
#include <QtCore/QSet>
namespace Foldera {
QString Catalog::assetOrderBlockReason(const QJsonObject& filters) {
    if(filters.value("root_id").toInteger()<=0||!filters.value("folder").isString()||filters.value("view").toString("all")!="all"||
       (filters.contains("_order_context")&&filters.value("_order_context")!="folder"))
        return Foldera::I18n::text("ui.f8e65aeda862");
    // Display options do not remove assets. Any other active condition is a result view,
    // including future filters, explicit ID subsets and paged results.
    const QSet<QString> displayKeys{"root_id","folder","view","sort","ascending","direct_children","hide_subfolders","_order_context","_temporary_time_sort"};
    for(auto it=filters.begin();it!=filters.end();++it) {
        if(displayKeys.contains(it.key())) continue;
        const auto value=it.value();const bool active=value.isString()?!value.toString().trimmed().isEmpty():value.isArray()?!value.toArray().isEmpty():value.isObject()?!value.toObject().isEmpty():value.isBool()?value.toBool():value.isDouble()?value.toDouble()!=0:false;
        if(it.key()=="ids"||active) return Foldera::I18n::text("ui.443f956af119");
    }
    const auto sort=filters.value("sort").toString("added");
    if(sort=="random") return Foldera::I18n::text("ui.857e2077090c");
    if(filters.value("_temporary_time_sort").toBool()) return Foldera::I18n::text("ui.93926c36be02");
    if(!QStringList{"manual","added","modified","name","size","rating","type","dimensions"}.contains(sort)) return Foldera::I18n::text("ui.a88bcc0f8aec");
    return {};
}
QString Catalog::assetOrderScope(const QJsonObject& filters) {
    if(!filters.contains("folder")) return "all";
    auto folder=QDir::cleanPath(QDir::fromNativeSeparators(filters.value("folder").toString()));
    if(folder==".") folder.clear();return "folder:"+folder;
}
void Catalog::saveAssetOrder(const QJsonObject& filters,const QJsonArray& orderedIds) {
    const auto root=filters.value("root_id").toInteger();
    if(root<=0 || orderedIds.isEmpty() || filters.value("view")=="removed") throw Error(Foldera::I18n::text("ui.f376adfcf620"));
    QJsonObject base{{"root_id",root},{"sort","manual"},{"_ids_only",true}};
    if(filters.contains("folder")) base["folder"]=filters.value("folder");
    const auto canonical=assets(base);QSet<qint64> available,selected;
    for(const auto& row:canonical) available.insert(row.value("id").toInteger());
    for(const auto& value:orderedIds) {const auto id=value.toInteger();if(!available.contains(id)||selected.contains(id)) throw Error(Foldera::I18n::text("ui.8a6232c9ae8c"));selected.insert(id);}
    QJsonArray merged;qsizetype next=0;
    for(const auto& row:canonical) {const auto id=row.value("id").toInteger();merged.append(selected.contains(id)?orderedIds[next++]:QJsonValue(id));}
    const auto scope=assetOrderScope(filters);
    transaction([&] {
        execute("INSERT INTO asset_order(root_id,scope,asset_id,position) SELECT ?,?,CAST(value AS INTEGER),CAST(key AS INTEGER) FROM json_each(?) WHERE true ON CONFLICT(root_id,scope,asset_id) DO UPDATE SET position=excluded.position",{root,scope,QString::fromUtf8(QJsonDocument(merged).toJson(QJsonDocument::Compact))});
        execute("INSERT INTO owned_library_dirty(root_id) VALUES(?) ON CONFLICT(root_id) DO UPDATE SET revision=owned_library_dirty.revision+1",{root});
    });
}
}
