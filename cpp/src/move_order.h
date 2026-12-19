#pragma once
#include "library.h"
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QSet>

namespace Foldera::Detail {
// Called in the same transaction as the path changes. Only destination folder
// scopes change; library-wide order and the source's saved positions stay intact.
inline QJsonObject applyMovedAssetOrder(Catalog& catalog,const Rows& moved,const QJsonObject& replay) {
    QJsonArray before,after;QSet<qint64> dirty;
    if(!replay.isEmpty()) {
        for(const auto& value:replay.value("entries").toArray()) {
            const auto row=value.toObject();const auto root=row.value("root_id");
            if(row.value("position").isNull())catalog.execute("DELETE FROM asset_order WHERE root_id=? AND scope=? AND asset_id=?",{root,row.value("scope"),row.value("asset_id")});
            else catalog.execute("INSERT INTO asset_order(root_id,scope,asset_id,position) VALUES(?,?,?,?) ON CONFLICT(root_id,scope,asset_id) DO UPDATE SET position=excluded.position",{root,row.value("scope"),row.value("asset_id"),row.value("position")});
            dirty.insert(root.toInteger());
        }
    } else {
        auto parent=[](const QString& path){auto result=QFileInfo(QDir::fromNativeSeparators(path)).path();return result=="."?QString():result;};
        // Prepending in reverse keeps the batch in the order supplied by the view.
        for(auto it=moved.crbegin();it!=moved.crend();++it) {
            const auto& move=*it;const auto oldParent=parent(move.value("from").toString()),newParent=parent(move.value("to").toString());
            if(oldParent==newParent)continue;
            const auto root=move.value("root_id"),id=move.value("id");
            auto folder=newParent;
            while(true) {
                // Common ancestors already contained this asset. The direct
                // destination still gets prepended when moving up to its own level.
                const bool previouslyContained=folder.isEmpty()||oldParent==folder||oldParent.startsWith(folder+'/');
                if(folder==newParent||!previouslyContained) {
                    const auto scope="folder:"+folder;
                    const auto previous=catalog.query("SELECT position FROM asset_order WHERE root_id=? AND scope=? AND asset_id=?",{root,scope,id});
                    QJsonObject entry{{"root_id",root},{"scope",scope},{"asset_id",id},{"position",previous.isEmpty()?QJsonValue(QJsonValue::Null):previous.first().value("position")}};before.append(entry);
                    catalog.execute("INSERT INTO asset_order(root_id,scope,asset_id,position) SELECT ?,?,?,COALESCE(MIN(position),0)-1 FROM asset_order WHERE root_id=? AND scope=? ON CONFLICT(root_id,scope,asset_id) DO UPDATE SET position=excluded.position",{root,scope,id,root,scope});
                    entry["position"]=catalog.query("SELECT position FROM asset_order WHERE root_id=? AND scope=? AND asset_id=?",{root,scope,id}).first().value("position");after.append(entry);dirty.insert(root.toInteger());
                }
                if(folder.isEmpty())break;folder=parent(folder);
            }
        }
    }
    for(const auto root:dirty)catalog.execute("INSERT INTO owned_library_dirty(root_id) VALUES(?) ON CONFLICT(root_id) DO UPDATE SET revision=owned_library_dirty.revision+1",{root});
    return {{"order_before",QJsonObject{{"entries",before}}},{"order_after",QJsonObject{{"entries",after}}}};
}
}
