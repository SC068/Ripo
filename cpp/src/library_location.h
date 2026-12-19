#pragma once
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>

namespace Foldera::LibraryLocation {
// A manifest is a boundary even when damaged: never scan its storage as loose files.
inline bool boundary(const QString& directory) {
    const QDir dir(directory);
    if(QFileInfo::exists(dir.filePath("library.json"))) return true;
    if(!QFileInfo(dir.filePath("images")).isDir()||!QFileInfo(dir.filePath("metadata")).isDir()) return false;
    const QRegularExpression uid("^[0-9a-f]{32}\\.json$",QRegularExpression::CaseInsensitiveOption);
    for(const auto& name:QDir(dir.filePath("metadata")).entryList({"*.json"},QDir::Files))
        if(uid.match(name).hasMatch()) return true;
    return QFileInfo::exists(dir.filePath(".cache/layout.bin"));
}
}
