#pragma once
#include "file_operations.h"
#include <QtCore/QObject>
#include <QtCore/QFutureWatcher>
#include <QtCore/QQueue>
#include <QtGui/QUndoGroup>
#include <QtGui/QUndoStack>
#include <atomic>
#include <memory>
namespace Foldera {
class FOLDERA_API LibrarySession final:public QObject {
    Q_OBJECT
public:
    using Operation=std::function<QJsonObject(Catalog&,const FileTask&)>;
    using Completion=std::function<void(const QJsonObject&)>;
    Catalog catalog;
private:
    struct Task {Operation operation;Completion completion;QString label;qint64 root;bool scanAfter,cancellable;bool retainOnCancel=false;std::function<void(const QString&)> failure;bool refreshAfter=true;};
    QQueue<Task> tasks;
    QFutureWatcher<QJsonObject> scanWatcher,fileWatcher;
    std::shared_ptr<std::atomic_bool> fileCancelled;
    void* scanner=nullptr;
    qint64 active=0,scanningRoot=0;
    bool pendingScan=false,pendingHash=false,closing=false,fileRunning=false,canCancel=false,cancelRequested=false;
    int pendingRemovals=0;
    int pendingTagEdits=0;
    int pendingFavoriteEdits=0;
    quint64 favoriteRevision=0;
    struct FavoriteEdit {qint64 root;QString uid;int value;quint64 revision;};
    QHash<qint64,FavoriteEdit> favoriteEdits;
    bool favoriteEditSucceeded=false;
    bool tagEditSucceeded=false;
    bool removalSucceeded=false;
    QUndoGroup undoGroup;
    QHash<qint64,QUndoStack*> stacks;
    void drain();
    void startScan(bool hash);
    void record(qint64 root,const QString& label,const std::function<void()>& undo,const std::function<void()>& redo);
    void changeFavorites(qint64 root,const QJsonArray& states,bool recordUndo=true);
public:
    explicit LibrarySession(const QString& directory,QObject* parent=nullptr);
    ~LibrarySession() override;
    qint64 activeLibrary() const {return active;}
    bool busy() const {return scanner||fileRunning;}
    bool cancelling() const {return cancelRequested;}
    bool cancellable() const {return !cancelling()&&(scanner||(fileRunning&&canCancel));}
    void transformImage(qint64 id,int operation,bool recordUndo=true);
    bool hasPendingOperations() const {return busy()||!tasks.isEmpty();}
    QUndoStack* stackFor(qint64 root);
    QUndoStack* undoStack() {return stackFor(active);}
    void activateLibrary(qint64 root,bool scan=true);
    void requestScan(bool hash=false);
    void cancel();
    void enqueue(const Operation& operation,const Completion& completion,const QString& label,qint64 root,bool scanAfter=true,bool cancellable=false,const std::function<void(const QString&)>& failure={},bool retainOnCancel=false,bool refreshAfter=true);
    void editMetadata(const QJsonArray& ids,const QString& field,const QJsonValue& value);
    void toggleFavorites(const QJsonArray& ids);
    bool isEditingFavorites() const {return pendingFavoriteEdits>0;}
    void editTags(qint64 root,const QJsonArray& ids,const QJsonArray& names,const QString& mode,const Completion& completion={});
    void tagOperation(qint64 root,const Operation& operation,const QString& label,const Completion& completion={},bool recordUndo=true);
    bool isEditingTags() const {return pendingTagEdits>0;}
    int applyGeneratedTags(qint64 root,const QJsonArray& results);
    void removeAssets(const QJsonArray& ids);
    bool isRemovingAssets() const {return pendingRemovals>0;}
    void renameAssets(const QJsonArray& changes,bool recordUndo=true,qint64 root=0);
    void moveAssets(const QJsonArray& changes,bool recordUndo=true,qint64 root=0,bool uniqueNames=true,const QJsonObject& orderState={});
    void moveItems(qint64 root,const QStringList& paths,const QString& target,const QJsonArray& changes,const QJsonArray& pairs={},bool uniqueNames=true,bool recordUndo=true,const QJsonObject& orderState={});
    void recordAssetOrder(const QJsonObject& filters,const QJsonArray& before,const QJsonArray& after);
    void importFiles(const QStringList& paths,const QString& target,qint64 root,bool recordUndo=true,bool moveOriginals=false);
    void renameFolder(qint64 root,const QString& relative,const QString& name,bool recordUndo=true);
signals:
    void refreshed();
    void metadataChanged(qint64 root,const QJsonArray& ids,const QString& field);
    void favoritesChanged(qint64 root,const QJsonArray& states);
    void favoritesSettled(bool success);
    void tagsChanged(qint64 root);
    void tagEditsSettled(bool success);
    void assetsRemovalSettled(qint64 root,const QJsonArray& ids);
    void removalsSettled(bool success);
    void libraryChanged(qint64 root);
    void busyChanged(bool busy);
    void progress(const QString& message);
    void error(const QString& message);
    void scanCompleted(qint64 root,const QJsonObject& result);
    void taskCompleted(qint64 root,const QString& label,const QJsonObject& result);
};
}
