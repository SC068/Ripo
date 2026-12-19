#pragma once
#include "native.h"
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QStringList>
#include <functional>
#include <stdexcept>

namespace Foldera {
using Rows = QList<QJsonObject>;
class Error : public std::runtime_error {
public:
    QString message;
    explicit Error(const QString& text):std::runtime_error(text.toUtf8().constData()),message(text) {}
};
QString canonical(const QString& path);
bool within(const QString& path,const QString& directory);
void validateFilename(const QString& name);
void validateLogicalPath(const QString& path);
qint64 modifiedNs(const QString& path);

// The same service is used by the standalone Qt application and the transitional
// binding. Each instance and its SQLite connection belong to one worker thread.
class FOLDERA_API Catalog {
    void* database_ = nullptr;
    bool owns_ = false;
    bool readOnly_ = false;
    mutable bool syncing_ = false;
    mutable QStringList warnings_;
    QJsonObject databaseCall(const QJsonObject& request) const;
    void initialize();
    void commitTagChange(QJsonObject& delta) const;
public:
    enum class OpenMode { Initialize, ReadOnly };
    QString dataDirectory;
    explicit Catalog(const QString& directory,OpenMode mode=OpenMode::Initialize);
    Catalog(void* database,const QString& directory);
    ~Catalog();
    Catalog(const Catalog&) = delete;
    Catalog& operator=(const Catalog&) = delete;
    QJsonObject execute(const QString& sql,const QJsonArray& parameters={}) const;
    Rows query(const QString& sql,const QJsonArray& parameters={}) const;
    void commit() const;
    void warn(const QString& message) const;
    QString takeWarnings() const;
    void verifyOwned(qint64 root,const QString& path={}) const;
    void rollback() const;
    void transaction(const std::function<void()>& operation) const;
    Rows roots(bool archived=false) const;
    QJsonObject openLibrary(const QString& path);
    qint64 addRoot(const QString& path);
    void relinkRoot(qint64 id,const QString& path,bool sync=true);
    QString pathFor(const QJsonObject& row) const;
    bool managed(qint64 root) const;
    bool isReadOnly() const {return readOnly_;}
    Rows basicAssets(const QJsonObject& filters) const;
    void syncOwned() const;
    void restoreOwned(qint64 root);
    QString createFolder(qint64 root,const QString& parent,const QString& name);
    QJsonObject ownFile(qint64 root,const QString& path,const QString& logical,const QString& source={},const QString& note={},bool moveOriginal=false);
    Rows assets(const QJsonObject& filters={}) const;
    Rows displayFolders(const QJsonObject& filters,const QString& defaultFolderColor) const;
    Rows displayRows(const QJsonObject& filters,const QString& defaultFolderColor) const;
    QJsonObject asset(qint64 id) const;
    static QString assetOrderScope(const QJsonObject& filters);
    static QString assetOrderBlockReason(const QJsonObject& filters);
    void saveAssetOrder(const QJsonObject& filters,const QJsonArray& orderedIds);
    void update(const QJsonArray& ids,const QJsonObject& changes);
    QJsonArray snapshot(const QJsonArray& ids) const;
    void restore(const QJsonArray& snapshot);
    void setTags(qint64 id,const QJsonArray& names);
    void setTags(const QJsonArray& ids,const QJsonArray& names,const QString& mode="replace",bool commitChanges=true);
    Rows tags(qint64 root=0) const;
    void renameTag(qint64 id,const QString& name,qint64 root=0);
    void deleteTag(qint64 id,qint64 root=0);
    QJsonObject tagReferences(qint64 root,const QJsonArray& tagIds) const;
    QJsonObject changeAssetTags(qint64 root,const QJsonArray& ids,const QJsonArray& names,const QString& mode);
    QJsonObject deleteLibraryTags(qint64 root,const QJsonArray& tagIds,const QString& fingerprint);
    QJsonObject renameLibraryTag(qint64 root,qint64 tagId,const QString& name);
    QJsonObject mergeLibraryTags(qint64 root,const QJsonArray& groups,const QString& fingerprint);
    QJsonObject applyTagDelta(qint64 root,const QJsonObject& delta,bool reverse);
    QStringList folderPaths(qint64 root) const;
    QJsonObject folderOrder(qint64 root) const;
    void setFolderOrder(qint64 root,const QJsonObject& positions);
    void placeFolders(qint64 root,const QStringList& paths,const QString& anchor,bool after=false);
    QJsonObject counts(qint64 root=0) const;
    Rows collections(qint64 root=0) const;
    void saveCollection(const QString& name,const QJsonObject& filters,qint64 root=0);
    void backup(const QString& path) const;
    QJsonValue dispatch(const QJsonObject& request);
};
FOLDERA_API QJsonArray validateTagMergeGroups(const QJsonArray& tags,const QJsonArray& groups);
}
