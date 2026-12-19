#pragma once
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QStringList>

namespace Foldera::Detail {
// Called only for newly inserted assets, inside the insertion transaction.
// Negative positions prepend without rewriting the existing manual order.
template<class Execute>
void prependImportedAsset(Execute&& execute, qint64 root, qint64 id, const QString& logical) {
    QStringList scopes{"all", "folder:"};
    auto parent = QFileInfo(QDir::fromNativeSeparators(logical)).path();
    while (!parent.isEmpty() && parent != ".") {
        scopes.append("folder:" + parent);
        parent = QFileInfo(parent).path();
    }
    for (const auto& scope : scopes)
        execute("INSERT INTO asset_order(root_id,scope,asset_id,position) "
                "SELECT ?,?,?,COALESCE(MIN(position),0)-1 FROM asset_order WHERE root_id=? AND scope=?",
                QJsonArray{root, scope, id, root, scope});
    execute("INSERT INTO owned_library_dirty(root_id) VALUES(?) "
            "ON CONFLICT(root_id) DO UPDATE SET revision=owned_library_dirty.revision+1", QJsonArray{root});
}
}
