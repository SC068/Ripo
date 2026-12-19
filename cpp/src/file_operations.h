#include "ui_language.h"
#pragma once
#include "library.h"
#include <atomic>

namespace Foldera {
struct FileTask {
    std::function<bool()> cancelled=[] {return false;};
    std::function<void(const QString&)> progress=[](const QString&) {};
    std::function<void(int)> phase=[](int) {};
    std::function<void(qint64,qint64)> transfer=[](qint64,qint64) {};
    void check() const {if(cancelled()) throw Error(Foldera::I18n::text("ui.83f4727f2b46"));}
};
class FOLDERA_API FileOperations {
    Catalog& catalog;
    QString libraryPath(qint64 root) const;
    int ownedRename(const QJsonArray& changes);
    QJsonObject ownedMove(const QJsonArray& changes,bool uniqueNames,bool commit=true,const QJsonObject& orderState={});
    QJsonObject ownedImport(const QStringList& sources,const QString& target,qint64 root,const FileTask& task);
    QJsonObject ownedUndoImport(const QJsonObject& result);
    QJsonObject ownedRenameFolder(qint64 root,const QString& relative,const QString& name);
    QJsonObject ownedMoveFolders(qint64 root,const QStringList& paths,const QString& target,const QJsonArray& pairs,bool commit=true);
    QJsonObject ownedDeleteFolders(qint64 root,const QStringList& paths);
    QString imageBackupDirectory(const QJsonObject& row) const;
    void removeImageBackups(const QJsonObject& row);
    void remapFolder(qint64 root,const QString& oldPath,const QString& newPath);
public:
    explicit FileOperations(Catalog& value):catalog(value) {}
    static QJsonObject convertEagle(const QString& source,const QString& destination,const FileTask& task={});
    static bool canTransformImage(const QJsonObject& row);
    QJsonObject transformImage(qint64 id,int operation,const FileTask& task={});
    int renameMany(const QJsonArray& changes);
    QJsonObject moveMany(const QJsonArray& changes,bool uniqueNames=true,const QJsonObject& orderState={});
    QJsonObject importFiles(const QStringList& sources,const QString& target,qint64 root,const FileTask& task={});
    QJsonObject importMovedFiles(const QStringList& sources,const QString& target,qint64 root,const FileTask& task={});
    QJsonObject undoImport(const QJsonObject& result);
    QJsonObject renameDirectory(qint64 root,const QString& relative,const QString& name);
    QJsonObject moveFolders(qint64 root,const QStringList& paths,const QString& target,const QJsonArray& pairs={});
    QJsonObject moveItems(qint64 root,const QStringList& paths,const QString& target,const QJsonArray& changes,const QJsonArray& pairs={},bool uniqueNames=true,const QJsonObject& orderState={});
    QJsonObject deleteFolders(qint64 root,const QStringList& paths);
    QJsonObject deleteRemovedAssets(qint64 root,const QJsonArray& ids);
    QJsonObject restoreFolders(qint64 root,const QStringList& groups);
    QJsonObject deleteRemovedItems(qint64 root,const QJsonArray& ids,const QStringList& groups);
    void exportMetadata(const Rows& rows,const QString& destination);
    QJsonObject exportCopies(const Rows& rows,const QString& target,const FileTask& task={});
    QJsonObject importMetadata(const QString& filename,qint64 root=0);
    static QStringList topFolders(const QStringList& paths);
};
}
