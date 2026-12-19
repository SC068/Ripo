#include "ui_language.h"
#include "library_session.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QtCore/QJsonDocument>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QFileInfo>
#include <QtCore/QSet>
namespace Foldera {
namespace {
QJsonArray captureAssets(Catalog& catalog,qint64 root,const QJsonArray& ids) {
    QJsonArray result;for(const auto& row:catalog.query("SELECT id,uid,instance_id FROM assets WHERE root_id=? AND id IN (SELECT value FROM json_each(?))",{root,QString::fromUtf8(QJsonDocument(ids).toJson(QJsonDocument::Compact))})) result.append(row);return result;
}
QJsonArray liveAssets(Catalog& catalog,qint64 root,const QJsonArray& identities) {
    QJsonArray result;for(const auto& row:catalog.query("SELECT a.id FROM json_each(?) j JOIN assets a ON a.id=json_extract(j.value,'$.id') AND a.uid=json_extract(j.value,'$.uid') AND a.instance_id=json_extract(j.value,'$.instance_id') WHERE a.root_id=?",{QString::fromUtf8(QJsonDocument(identities).toJson(QJsonDocument::Compact)),root})) result.append(row.value("id"));return result;
}
QJsonArray favoriteStates(Catalog& catalog,qint64 root,const QJsonArray& ids) {
    QJsonArray result;for(const auto& row:catalog.query("SELECT id,uid,instance_id,favorite FROM assets WHERE root_id=? AND id IN (SELECT value FROM json_each(?))",{root,QString::fromUtf8(QJsonDocument(ids).toJson(QJsonDocument::Compact))})) result.append(row);return result;
}
class CallbackCommand:public QUndoCommand {
    std::function<void()> reverse,forward;
    bool first=true;
public:
    CallbackCommand(const QString& label,const std::function<void()>& undo,const std::function<void()>& redo):QUndoCommand(label),reverse(undo),forward(redo) {}
    void undo() override {reverse();}
    void redo() override {if(first) first=false;else forward();}
};
void scanEvent(int kind,const char* encoded,void* user) {
    auto* session=static_cast<LibrarySession*>(user);const auto data=QJsonDocument::fromJson(encoded).object();QMetaObject::invokeMethod(session,[session,kind,data]{if(kind==1) emit session->progress(data.value("message").toString());else if(kind==2) emit session->refreshed();},Qt::QueuedConnection);
}
}
LibrarySession::LibrarySession(const QString& directory,QObject* parent):QObject(parent),catalog(directory) {
    connect(this,&LibrarySession::refreshed,this,[this]{const auto warning=catalog.takeWarnings();if(!warning.isEmpty())emit error(warning);});
    connect(&scanWatcher,&QFutureWatcher<QJsonObject>::finished,this,[this]{const auto result=scanWatcher.result();foldera_scan_destroy(scanner);scanner=nullptr;const bool stopped=result.value("cancelled").toBool();cancelRequested=false;emit progress(stopped?Foldera::I18n::text("ui.242013c8b559"):Foldera::I18n::text("ui.abb5c6044e01"));emit scanCompleted(scanningRoot,result);emit refreshed();emit busyChanged(busy());drain();});
    if(!catalog.query("SELECT 1 FROM owned_dirty UNION ALL SELECT 1 FROM owned_tombstones UNION ALL SELECT 1 FROM owned_library_dirty LIMIT 1").isEmpty()) {
        QTimer::singleShot(0,this,[this]{
            enqueue([](Catalog& worker,const FileTask&){worker.syncOwned();return QJsonObject{{"silent_completion",true}};},{},Foldera::I18n::text("ui.ebcd3c3be67f"),active,false);
        });
    }
}
LibrarySession::~LibrarySession() {closing=true;tasks.clear();disconnect(&scanWatcher,nullptr,this,nullptr);disconnect(&fileWatcher,nullptr,this,nullptr);if(scanner) foldera_scan_cancel(scanner);if(fileCancelled) fileCancelled->store(true);scanWatcher.waitForFinished();fileWatcher.waitForFinished();if(scanner) {foldera_scan_destroy(scanner);scanner=nullptr;}}
QUndoStack* LibrarySession::stackFor(qint64 root) {if(!stacks.contains(root)) {auto* stack=new QUndoStack(this);undoGroup.addStack(stack);stacks.insert(root,stack);}return stacks[root];}
void LibrarySession::activateLibrary(qint64 root,bool scan) {if(root) {bool found=false;for(const auto& row:catalog.roots()) if(row.value("id").toInteger()==root) found=true;if(!found) throw Error(Foldera::I18n::text("ui.c3f5875ec063"));}if(root!=active&&scanner) foldera_scan_cancel(scanner);active=root;undoGroup.setActiveStack(stackFor(root));pendingScan=scan&&root&&!catalog.managed(root);pendingHash=false;emit libraryChanged(root);emit refreshed();drain();}
void LibrarySession::requestScan(bool hash) {if(!active||closing) return;pendingScan=true;pendingHash=hash;if(hash&&scanner) foldera_scan_cancel(scanner);drain();}
void LibrarySession::cancel() {if(!cancellable())return;cancelRequested=true;pendingScan=false;pendingHash=false;tasks.removeIf([](const Task& task){return !task.retainOnCancel;});if(scanner) foldera_scan_cancel(scanner);if(fileRunning&&canCancel&&fileCancelled) fileCancelled->store(true);emit progress(Foldera::I18n::text("ui.e8e08b0f61dd"));emit busyChanged(busy());}
void LibrarySession::enqueue(const Operation& operation,const Completion& completion,const QString& label,qint64 root,bool scanAfter,bool cancellable,const std::function<void(const QString&)>& failure,bool retainOnCancel,bool refreshAfter) {if(closing) {if(failure)failure(Foldera::I18n::text("ui.d81a7dd6cbd5"));return;}tasks.enqueue({operation,completion,label,root,scanAfter,cancellable,retainOnCancel,failure,refreshAfter});if(scanner) foldera_scan_cancel(scanner);drain();}
void LibrarySession::drain() {
    if(closing||scanner||fileRunning) return;
    if(tasks.isEmpty()) {if(pendingScan&&active) {const bool hash=pendingHash;pendingScan=false;pendingHash=false;startScan(hash);}return;}
    const auto task=tasks.dequeue();fileRunning=true;cancelRequested=false;canCancel=task.cancellable;fileCancelled=std::make_shared<std::atomic_bool>(false);const auto cancellation=fileCancelled;const auto directory=catalog.dataDirectory;QPointer<LibrarySession> safe(this);emit progress(I18n::text("task.running").arg(task.label));emit busyChanged(true);
    disconnect(&fileWatcher,nullptr,this,nullptr);
    connect(&fileWatcher,&QFutureWatcher<QJsonObject>::finished,this,[this,task]{
        const auto outcome=fileWatcher.result();const bool stopped=fileCancelled&&fileCancelled->load();cancelRequested=false;fileRunning=false;canCancel=false;fileCancelled.reset();
        if(outcome.value("ok").toBool()) {auto result=outcome.value("result").toObject();if(stopped)result["cancelled"]=true;try {if(task.completion) task.completion(result);emit taskCompleted(task.root,task.label,result);if(!result.value("warning").toString().isEmpty())emit error(result.value("warning").toString());}catch(const std::exception& e) {emit error(QString::fromUtf8(e.what()));}if(task.scanAfter&&task.root==active&&!catalog.managed(task.root)) pendingScan=true;}
        else if(task.failure) task.failure(outcome.value("error").toString());
        else if(outcome.value("cancelled").toBool()) emit taskCompleted(task.root,task.label,QJsonObject{{"count",0},{"cancelled",true}});else emit error(outcome.value("error").toString());if(task.refreshAfter&&task.root==active) emit refreshed();emit busyChanged(busy());QTimer::singleShot(0,this,[this]{drain();});
    });
    fileWatcher.setFuture(QtConcurrent::run([task,cancellation,directory,safe]{QJsonObject outcome;try {Catalog worker(directory);FileTask context;context.cancelled=[cancellation,can=task.cancellable]{return can&&cancellation->load();};context.progress=[safe](const QString& message){if(safe) QMetaObject::invokeMethod(safe,[safe,message]{if(safe) emit safe->progress(message);},Qt::QueuedConnection);};auto result=task.operation(worker,context);const auto warning=worker.takeWarnings();if(!warning.isEmpty())result["warning"]=result.value("warning").toString()+warning;outcome={{"ok",true},{"result",result}};}catch(const std::exception& e) {outcome={{"ok",false},{"error",QString::fromUtf8(e.what())},{"cancelled",task.cancellable&&cancellation->load()}};}return outcome;}));
}
void LibrarySession::startScan(bool hash) {cancelRequested=false;scanner=foldera_scan_create();scanningRoot=active;const auto request=QJsonDocument(QJsonObject{{"data",catalog.dataDirectory},{"roots",QJsonArray{active}},{"hash",hash},{"lazy",true}}).toJson(QJsonDocument::Compact);void* worker=scanner;emit busyChanged(true);scanWatcher.setFuture(QtConcurrent::run([this,worker,request]{auto* raw=static_cast<char*>(foldera_scan_run(worker,request.constData(),scanEvent,nullptr,this));if(!raw) return QJsonObject{{"errors",QJsonArray{Foldera::I18n::text("ui.0b70325b9c8a")}}};const auto result=QJsonDocument::fromJson(raw).object();foldera_free(raw);try {Catalog worker(catalog.dataDirectory);worker.syncOwned();}catch(const std::exception&) {}return result;}));}
void LibrarySession::record(qint64 root,const QString& label,const std::function<void()>& undo,const std::function<void()>& redo) {stackFor(root)->push(new CallbackCommand(label,undo,redo));}
void LibrarySession::recordAssetOrder(const QJsonObject& filters,const QJsonArray& before,const QJsonArray& after) {
    const auto root=filters.value("root_id").toInteger();if(!root||before==after) return;
    auto combined=before;for(const auto& id:after)if(!combined.contains(id))combined.append(id);const auto identities=captureAssets(catalog,root,combined);
    auto restore=[this,filters,root,identities](const QJsonArray& ids) {
        enqueue([filters,ids,root,identities](Catalog& worker,const FileTask&) {const auto live=liveAssets(worker,root,identities);for(const auto& id:ids)if(!live.contains(id))throw Error(Foldera::I18n::text("ui.705591ce0327"));worker.saveAssetOrder(filters,ids);return QJsonObject();},{},Foldera::I18n::text("ui.1f16a84aa449"),root,false);
    };
    record(root,Foldera::I18n::text("ui.2e766d41cd93"),[restore,before]{restore(before);},[restore,after]{restore(after);});
}
void LibrarySession::transformImage(qint64 id,int operation,bool recordUndo) {
    const auto asset=catalog.asset(id);const auto root=asset.value("root_id").toInteger();const auto uid=asset.value("instance_id");if(asset.isEmpty()||!root)return;
    enqueue([id,root,uid,operation](Catalog& worker,const FileTask& task){const auto current=worker.asset(id);if(current.value("root_id").toInteger()!=root||current.value("instance_id")!=uid)throw Error(Foldera::I18n::text("ui.e3c14566f210"));return FileOperations(worker).transformImage(id,operation,task);},[this,id,root,uid,operation,recordUndo](const QJsonObject&){if(recordUndo){auto apply=[this,id,root,uid](int step){const auto current=catalog.asset(id);if(current.value("root_id").toInteger()!=root||current.value("instance_id")!=uid){emit error(Foldera::I18n::text("ui.cf69dad0ad8b"));return;}transformImage(id,step,false);};record(root,Foldera::I18n::text("ui.9393fa8872d2"),[apply,operation]{apply(operation==0?3:operation==3?0:operation);},[apply,operation]{apply(operation);});}},Foldera::I18n::text("ui.9393fa8872d2"),root,false);
}
void LibrarySession::editMetadata(const QJsonArray& ids,const QString& field,const QJsonValue& value) {
    if(field=="favorite") {
        if(ids.isEmpty()||closing) return;
        try {auto states=favoriteStates(catalog,active,ids);for(int i=0;i<states.size();++i) {auto row=states[i].toObject();row["favorite"]=(value.isBool()?value.toBool():value.toInt()!=0)?1:0;states[i]=row;}changeFavorites(active,states);}
        catch(const std::exception& e) {emit error(QString::fromUtf8(e.what()));}return;
    }
    if(field.startsWith("tags_")) {editTags(active,ids,value.toArray(),field.mid(5));return;}
    if((isEditingTags()||isEditingFavorites())&&!ids.isEmpty()&&!closing) {
        try {
            const auto root=active;const auto identities=captureAssets(catalog,active,ids);if(!pendingTagEdits) tagEditSucceeded=false;++pendingTagEdits;
            const Completion done=[this,root,identities](const QJsonObject& result) {
                const auto before=result.value("before").toArray(),after=result.value("after").toArray();
                if(before!=after) {
                    tagEditSucceeded=true;
                    auto restore=[this,root,identities](const QJsonArray& state) {enqueue([root,state,identities](Catalog& worker,const FileTask&) {const auto valid=liveAssets(worker,root,identities);QJsonArray owned;for(const auto& value:state) if(valid.contains(value.toObject().value("id"))) owned.append(value);worker.restore(owned);return QJsonObject();},{},Foldera::I18n::text("ui.4a49d8befe54"),root,false);};
                    record(root,Foldera::I18n::text("ui.889d0763372f"),[restore,before]{restore(before);},[restore,after]{restore(after);});
                }
                if(result.contains("error")) emit error(result.value("error").toString());
                --pendingTagEdits;if(!pendingTagEdits) emit tagEditsSettled(tagEditSucceeded);
            };
            tasks.enqueue({[root,identities,field,value](Catalog& worker,const FileTask&) {const auto selected=liveAssets(worker,root,identities);const auto before=worker.snapshot(selected);worker.update(selected,{{field,value}});return QJsonObject{{"before",before},{"after",worker.snapshot(selected)}};},done,Foldera::I18n::text("ui.889d0763372f"),root,false,false,true,[done](const QString& message){done({{"error",message}});}});
            drain();
        }catch(const std::exception& error) {emit this->error(QString::fromUtf8(error.what()));}
        return;
    }
    if(ids.isEmpty()||closing) return;try {const auto selected=liveAssets(catalog,active,captureAssets(catalog,active,ids));const auto before=catalog.snapshot(selected);if(field.startsWith("tags_")) catalog.setTags(selected,value.toArray(),field.mid(5));else catalog.update(selected,{{field,value}});const auto after=catalog.snapshot(selected);if(before==after) return;const auto root=catalog.asset(ids.first().toInteger()).value("root_id").toInteger();const QMap<QString,QString> labels{{"favorite",Foldera::I18n::text("ui.60a53514eb92")},{"rating",Foldera::I18n::text("ui.96fff2e26c8d")},{"note",Foldera::I18n::text("ui.2d22af42a79f")},{"source",Foldera::I18n::text("ui.938db224979d")},{"hidden",Foldera::I18n::text("ui.71586fef8e9c")},{"tags_add",Foldera::I18n::text("ui.795cbff909c4")},{"tags_remove",Foldera::I18n::text("ui.6fe8fc1819da")},{"tags_replace",Foldera::I18n::text("ui.af477ff66ee6")}};record(root,labels.value(field,Foldera::I18n::text("ui.b01a30e4b06f")),[this,before,root,selected,field]{try {catalog.restore(before);if(field=="rating"||field=="note"||field=="source")emit metadataChanged(root,selected,field);else emit refreshed();}catch(const std::exception& e) {emit error(QString::fromUtf8(e.what()));}},[this,after,root,selected,field]{try {catalog.restore(after);if(field=="rating"||field=="note"||field=="source")emit metadataChanged(root,selected,field);else emit refreshed();}catch(const std::exception& e) {emit error(QString::fromUtf8(e.what()));}});if(field=="rating"||field=="note"||field=="source")emit metadataChanged(root,selected,field);else emit refreshed();}catch(const std::exception& e) {emit error(QString::fromUtf8(e.what()));}
}
void LibrarySession::toggleFavorites(const QJsonArray& ids) {
    if(ids.isEmpty()||closing) return;
    try {
        auto states=favoriteStates(catalog,active,ids);bool all=!states.isEmpty();
        for(const auto& state:states) {const auto row=state.toObject();const auto it=favoriteEdits.constFind(row.value("id").toInteger());const int value=it!=favoriteEdits.cend()&&it->root==active&&it->uid==row.value("uid").toString()?it->value:row.value("favorite").toInt();all&=value!=0;}
        for(int i=0;i<states.size();++i) {auto row=states[i].toObject();row["favorite"]=all?0:1;states[i]=row;}changeFavorites(active,states);
    }catch(const std::exception& e) {emit error(QString::fromUtf8(e.what()));}
}
void LibrarySession::changeFavorites(qint64 root,const QJsonArray& states,bool recordUndo) {
    if(closing||!root||states.isEmpty()) return;
    if(!pendingFavoriteEdits) favoriteEditSucceeded=false;
    ++pendingFavoriteEdits;const auto revision=++favoriteRevision;QJsonArray optimistic;
    for(const auto& state:states) {auto row=state.toObject();favoriteEdits.insert(row.value("id").toInteger(),{root,row.value("uid").toString(),row.value("favorite").toInt(),revision});row["pending"]=true;optimistic.append(row);}
    emit favoritesChanged(root,optimistic);
    const Completion done=[this,root,states,revision,recordUndo](const QJsonObject& result) {
        const auto before=result.value("before").toArray(),after=result.value("after").toArray();
        if(!before.isEmpty()&&before!=after) {
            favoriteEditSucceeded=true;
            if(recordUndo) record(root,Foldera::I18n::text("ui.60a53514eb92"),[this,root,before]{changeFavorites(root,before,false);},[this,root,after]{changeFavorites(root,after,false);});
        } else if(!recordUndo&&!result.contains("error")) favoriteEditSucceeded=true;
        QJsonArray actual=after;
        if(!result.contains("after")) {try {QJsonArray ids;for(const auto& state:states) ids.append(state.toObject().value("id"));actual=favoriteStates(catalog,root,ids);}catch(const std::exception&) {}}
        QHash<qint64,QJsonObject> saved;for(const auto& value:actual) saved.insert(value.toObject().value("id").toInteger(),value.toObject());
        QJsonArray settled;
        for(const auto& state:states) {
            auto row=state.toObject();const auto id=row.value("id").toInteger();auto it=favoriteEdits.find(id);
            if(it!=favoriteEdits.end()&&it->revision==revision) favoriteEdits.erase(it);
            const auto pending=favoriteEdits.constFind(id);const bool waiting=pending!=favoriteEdits.cend()&&pending->root==root&&pending->uid==row.value("uid").toString();
            row["favorite"]=waiting?pending->value:saved.value(id).value("favorite").toInt();row["pending"]=waiting;settled.append(row);
        }
        emit favoritesChanged(root,settled);
        if(result.contains("error")) emit error(result.value("error").toString());
        --pendingFavoriteEdits;if(!pendingFavoriteEdits) emit favoritesSettled(favoriteEditSucceeded);
    };
    const Operation operation=[root,states](Catalog& worker,const FileTask&) {
        QJsonArray ids;for(const auto& state:states) ids.append(state.toObject().value("id"));
        const auto existing=favoriteStates(worker,root,ids);QHash<qint64,QString> identities;for(const auto& state:states) identities.insert(state.toObject().value("id").toInteger(),state.toObject().value("instance_id").toString());
        QJsonArray before;for(const auto& state:existing) if(identities.value(state.toObject().value("id").toInteger())==state.toObject().value("instance_id").toString()) before.append(state);
        QJsonObject result{{"before",before},{"silent_completion",true}};
        try {worker.transaction([&] {for(const auto& state:states) {const auto row=state.toObject();worker.execute("UPDATE assets SET favorite=? WHERE root_id=? AND id=? AND uid=? AND instance_id=? AND favorite<>?",{row.value("favorite"),root,row.value("id"),row.value("uid"),row.value("instance_id"),row.value("favorite")});}});}
        catch(const std::exception& e) {result["error"]=QString::fromUtf8(e.what());}
        QJsonArray after;for(const auto& state:favoriteStates(worker,root,ids)) if(identities.value(state.toObject().value("id").toInteger())==state.toObject().value("instance_id").toString()) after.append(state);result["after"]=after;return result;
    };
    tasks.enqueue({operation,done,Foldera::I18n::text("ui.764a40f40309"),root,false,false,true,[done](const QString& message){done({{"error",message}});},false});
    if(scanner) foldera_scan_cancel(scanner);drain();
}
void LibrarySession::editTags(qint64 root,const QJsonArray& ids,const QJsonArray& names,const QString& mode,const Completion& completion) {
    try {
        const auto identities=captureAssets(catalog,root,ids);
        tagOperation(root,[root,identities,names,mode](Catalog& worker,const FileTask&) {return worker.changeAssetTags(root,liveAssets(worker,root,identities),names,mode);},mode=="remove"?Foldera::I18n::text("ui.6fe8fc1819da"):Foldera::I18n::text("ui.cdcd9666ff73"),completion);
    }catch(const std::exception& error) {const auto message=QString::fromUtf8(error.what());if(completion) completion({{"error",message}});emit this->error(message);}
}
void LibrarySession::tagOperation(qint64 root,const Operation& operation,const QString& label,const Completion& completion,bool recordUndo) {
    if(closing||!root) {if(completion) completion({{"error",Foldera::I18n::text("ui.aac91f154824")}});return;}
    if(!pendingTagEdits) tagEditSucceeded=false;
    ++pendingTagEdits;
    const Completion done=[this,root,label,completion,recordUndo](const QJsonObject& result) {
        const bool changed=!result.value("added").toArray().isEmpty()||!result.value("removed").toArray().isEmpty();
        if(changed||(!recordUndo&&!result.contains("error"))) tagEditSucceeded=true;
        if(recordUndo&&changed) {
            auto restore=[this,root,result](bool reverse) {tagOperation(root,[root,result,reverse](Catalog& worker,const FileTask&) {auto delta=worker.applyTagDelta(root,result,reverse);QJsonArray ids;QSet<qint64> seen;for(const auto* key:{"added","removed"})for(const auto& value:result.value(key).toArray()){const auto id=value.toObject().value("id");if(!seen.contains(id.toInteger())){seen.insert(id.toInteger());ids.append(id);}}delta["changed_ids"]=ids;return delta;},reverse?Foldera::I18n::text("ui.f221fa2e5a2c"):Foldera::I18n::text("ui.62c99ff83a23"),{},false);};
            record(root,label,[restore]{restore(true);},[restore]{restore(false);});
        }
        if(completion) completion(result);
        if(result.contains("error")) emit error(result.value("error").toString());
        if(result.contains("warning")) emit error(result.value("warning").toString());
        QJsonArray changedIds=result.value("changed_ids").toArray();QSet<qint64> seen;for(const auto& id:changedIds)seen.insert(id.toInteger());
        for(const auto* key:{"added","removed"})for(const auto& value:result.value(key).toArray()){const auto id=value.toObject().value("id");if(!seen.contains(id.toInteger())){seen.insert(id.toInteger());changedIds.append(id);}}
        if(!changedIds.isEmpty())emit metadataChanged(root,changedIds,"tags");
        emit tagsChanged(root);
        --pendingTagEdits;if(!pendingTagEdits) emit tagEditsSettled(tagEditSucceeded);
    };
    tasks.enqueue({operation,done,label,root,false,false,true,[done](const QString& message){done({{"error",message}});},false});
    if(scanner) foldera_scan_cancel(scanner);drain();
}
void LibrarySession::removeAssets(const QJsonArray& ids) {
    if(ids.isEmpty()||closing) return;
    const auto root=active;
    if(!pendingRemovals) removalSucceeded=false;
    ++pendingRemovals;
    const auto identities=captureAssets(catalog,root,ids);
    const Operation operation=[ids,root,identities](Catalog& worker,const FileTask&) {
        try {
            QJsonArray owned;
            for(const auto& id:liveAssets(worker,root,identities)) {
                const auto row=worker.asset(id.toInteger());
                if(row.value("root_id").toInteger()==root&&!row.value("hidden").toInt()) owned.append(id);
            }
            const auto before=worker.snapshot(owned);
            worker.update(owned,{{"hidden",1}});
            return QJsonObject{{"before",before},{"after",worker.snapshot(owned)}};
        } catch(const std::exception& e) {return QJsonObject{{"error",QString::fromUtf8(e.what())}};}
    };
    const Completion completion=[this,root,ids](const QJsonObject& result) {
        if(result.contains("error")) emit error(result.value("error").toString());
        else {
            const auto before=result.value("before").toArray(),after=result.value("after").toArray();
            if(before!=after) {
                removalSucceeded=true;
                record(root,Foldera::I18n::text("ui.361bdf3f36e3"),[this,before]{try {catalog.restore(before);emit refreshed();}catch(const std::exception& e) {emit error(QString::fromUtf8(e.what()));}},[this,after]{try {catalog.restore(after);emit refreshed();}catch(const std::exception& e) {emit error(QString::fromUtf8(e.what()));}});
            }
        }
        --pendingRemovals;
        emit assetsRemovalSettled(root,ids);
        if(!pendingRemovals) emit removalsSettled(removalSucceeded);
    };
    tasks.enqueue({operation,completion,Foldera::I18n::text("ui.361bdf3f36e3"),root,false,false,true,[completion](const QString& message){completion({{"error",message}});}});
    if(scanner) foldera_scan_cancel(scanner);
    drain();
}
int LibrarySession::applyGeneratedTags(qint64 root,const QJsonArray& results) {
    if(closing||!root) return 0;
    QJsonArray before,after;int count=0;
    catalog.transaction([&] {
        QSet<qint64> seen;
        for(const auto& item:results) {
            const auto result=item.toObject();const auto id=result.value("id").toInteger();if(seen.contains(id)) continue;seen.insert(id);
            const auto row=catalog.asset(id);const auto path=catalog.pathFor(row);
            if(row.isEmpty()||row.value("root_id").toInteger()!=root||row.value("uid")!=result.value("uid")||(result.contains("instance_id")&&row.value("instance_id")!=result.value("instance_id"))||row.value("hidden").toInt()||row.value("kind")!="image"||path!=result.value("path").toString()||!QFileInfo(path).isFile()||([&]{try{return modifiedNs(path)!=result.value("mtime").toInteger();}catch(const std::exception&){return true;}})()||QFileInfo(path).size()!=result.value("size").toInteger()) continue;
            const auto previous=row.value("tags").toArray();auto tags=previous;QSet<QString> names;for(const auto& tag:tags) names.insert(tag.toString().toCaseFolded());
            for(const auto& tag:result.value("tags").toArray()) {const auto name=tag.toString().trimmed();if(name.isEmpty()||name.size()>80||names.contains(name.toCaseFolded())) continue;names.insert(name.toCaseFolded());tags.append(name);}
            if(tags.isEmpty()) continue;
            ++count;if(tags==previous) continue;
            before.append(QJsonObject{{"id",id},{"uid",row.value("uid")},{"instance_id",row.value("instance_id")},{"tags",previous}});
            catalog.setTags(id,tags);after.append(QJsonObject{{"id",id},{"uid",row.value("uid")},{"instance_id",row.value("instance_id")},{"tags",tags}});
        }
    });
    if(!before.isEmpty()) {
        auto restore=[this,root](const QJsonArray& values) {try {catalog.transaction([&] {for(const auto& item:values) {const auto value=item.toObject();const auto id=value.value("id").toInteger();const auto row=catalog.asset(id);if(!row.isEmpty()&&row.value("root_id").toInteger()==root&&row.value("instance_id")==value.value("instance_id")) catalog.setTags(id,value.value("tags").toArray());}});emit refreshed();}catch(const std::exception& e) {emit error(QString::fromUtf8(e.what()));}};
        record(root,Foldera::I18n::text("ui.dd657e9eb3cc"),[restore,before]{restore(before);},[restore,after]{restore(after);});emit refreshed();
    }
    return count;
}
void LibrarySession::renameAssets(const QJsonArray& changes,bool recordUndo,qint64 root) {
    if(!changes.isEmpty()&&!changes.first().isArray()){renameAssets(QJsonArray{QJsonValue(changes)},recordUndo,root);return;}
    if(!root) root=active;QJsonArray before,expected;
    for(const auto& value:changes) {const auto pair=value.toArray();if(pair.size()<2)throw Error(Foldera::I18n::text("error.invalid_rename"));const auto row=catalog.asset(pair[0].toInteger());if(row.value("root_id").toInteger()!=root||(pair.size()>2&&pair[2]!=row.value("instance_id")))throw Error(Foldera::I18n::text("ui.dad6f901ce5e"));before.append(QJsonArray{pair[0],row.value("name"),row.value("instance_id")});expected.append(QJsonArray{pair[0],pair[1],row.value("instance_id")});}
    enqueue([expected,root](Catalog& worker,const FileTask&){QJsonArray actual;for(const auto& value:expected){const auto pair=value.toArray();const auto row=worker.asset(pair[0].toInteger());if(row.value("root_id").toInteger()!=root||row.value("instance_id")!=pair[2])throw Error(Foldera::I18n::text("ui.dad6f901ce5e"));actual.append(QJsonArray{pair[0],pair[1]});}return QJsonObject{{"count",FileOperations(worker).renameMany(actual)}};},[this,before,expected,root,recordUndo](const QJsonObject& result){if(recordUndo&&result.value("count").toInt()) record(root,Foldera::I18n::text("ui.0d0cbac2eee5"),[this,before,root]{renameAssets(before,false,root);},[this,expected,root]{renameAssets(expected,false,root);});},Foldera::I18n::text("ui.0d0cbac2eee5"),root);
}
void LibrarySession::moveAssets(const QJsonArray& changes,bool recordUndo,qint64 root,bool uniqueNames,const QJsonObject& orderState) {
    if(!changes.isEmpty()&&!changes.first().isArray()){moveAssets(QJsonArray{QJsonValue(changes)},recordUndo,root,uniqueNames,orderState);return;}
    if(!root)root=active;QJsonArray expected;for(const auto& value:changes){const auto pair=value.toArray();if(pair.size()<2)throw Error(Foldera::I18n::text("error.invalid_move"));const auto row=catalog.asset(pair[0].toInteger());if(row.value("root_id").toInteger()!=root||(pair.size()>2&&pair[2]!=row.value("instance_id")))throw Error(Foldera::I18n::text("ui.abed6e95945f"));expected.append(QJsonArray{pair[0],pair[1],row.value("instance_id")});}
    enqueue([expected,root,uniqueNames,orderState](Catalog& worker,const FileTask&){QJsonArray actual;for(const auto& value:expected){const auto pair=value.toArray();const auto row=worker.asset(pair[0].toInteger());if(row.value("root_id").toInteger()!=root||row.value("instance_id")!=pair[2])throw Error(Foldera::I18n::text("ui.abed6e95945f"));actual.append(QJsonArray{pair[0],pair[1]});}auto result=FileOperations(worker).moveMany(actual,uniqueNames,orderState);for(const auto& key:{"undo","redo"}){QJsonArray guarded;for(const auto& value:result.value(key).toArray()){auto pair=value.toArray();pair.append(worker.asset(pair[0].toInteger()).value("instance_id"));guarded.append(pair);}result[key]=guarded;}return result;},[this,root,recordUndo](const QJsonObject& result){if(recordUndo&&result.value("count").toInt()){const auto undo=result.value("undo").toArray(),redo=result.value("redo").toArray();const auto before=result.value("order_before").toObject(),after=result.value("order_after").toObject();record(root,Foldera::I18n::text("ui.7a9f04f0b2df"),[this,undo,root,before]{moveAssets(undo,false,root,false,before);},[this,redo,root,after]{moveAssets(redo,false,root,false,after);});}},Foldera::I18n::text("ui.7a9f04f0b2df"),root);
}
void LibrarySession::moveItems(qint64 root,const QStringList& paths,const QString& target,const QJsonArray& changes,const QJsonArray& pairs,bool uniqueNames,bool recordUndo,const QJsonObject& orderState) {
    QJsonArray expected;
    for(const auto& value:changes){
        const auto pair=value.toArray();if(pair.size()<2)throw Error(Foldera::I18n::text("error.invalid_move"));
        const auto row=catalog.asset(pair[0].toInteger());
        if(row.value("root_id").toInteger()!=root||(pair.size()>2&&pair[2]!=row.value("instance_id")))throw Error(Foldera::I18n::text("ui.abed6e95945f"));
        expected.append(QJsonArray{pair[0],pair[1],row.value("instance_id")});
    }
    enqueue([root,paths,target,expected,pairs,uniqueNames,orderState](Catalog& worker,const FileTask&){
        QJsonArray actual;
        for(const auto& value:expected){const auto p=value.toArray();const auto row=worker.asset(p[0].toInteger());
            if(row.value("root_id").toInteger()!=root||row.value("instance_id")!=p[2]||row.value("hidden").toInt())throw Error(Foldera::I18n::text("ui.abed6e95945f"));
            actual.append(QJsonArray{p[0],p[1]});
        }
        auto result=FileOperations(worker).moveItems(root,paths,target,actual,pairs,uniqueNames,orderState);
        for(const auto& key:{"undo","redo"}){QJsonArray guarded;for(const auto& value:result.value(key).toArray()){auto p=value.toArray();p.append(worker.asset(p[0].toInteger()).value("instance_id"));guarded.append(p);}result[key]=guarded;}
        return result;
    },[this,root,recordUndo](const QJsonObject& result){
        if(!recordUndo||!result.value("count").toInt())return;
        const auto pairs=result.value("pairs").toArray(),undo=result.value("undo").toArray(),redo=result.value("redo").toArray();
        const auto before=result.value("order_before").toObject(),after=result.value("order_after").toObject();
        QJsonArray reverse;for(const auto& value:pairs){const auto p=value.toArray();reverse.prepend(QJsonArray{p[1],p[0]});}
        record(root,Foldera::I18n::text("ui.fc6bb436b8ca"),
            [this,root,undo,reverse,before]{moveItems(root,{},QString(),undo,reverse,false,false,before);},
            [this,root,redo,pairs,after]{moveItems(root,{},QString(),redo,pairs,false,false,after);});
    },Foldera::I18n::text("ui.fc6bb436b8ca"),root);
}
void LibrarySession::importFiles(const QStringList& paths,const QString& target,qint64 root,bool recordUndo,bool moveOriginals) {
    auto state=std::make_shared<QJsonObject>();auto operation=[paths,target,root,moveOriginals](Catalog& worker,const FileTask& task){return moveOriginals?FileOperations(worker).importMovedFiles(paths,target,root,task):FileOperations(worker).importFiles(paths,target,root,task);};
    enqueue(operation,[this,paths,target,root,recordUndo,state,operation](const QJsonObject& result){*state=result;if(recordUndo&&result.value("count").toInt()) record(root,Foldera::I18n::text("ui.c0fb30a4372f"),[this,state,root]{enqueue([state](Catalog& worker,const FileTask&){auto result=FileOperations(worker).undoImport(*state);result["undo_operation"]=true;return result;},{},Foldera::I18n::text("ui.03fdd245b1a2"),root);},[this,state,root,operation]{enqueue(operation,[state](const QJsonObject& redone){*state=redone;},Foldera::I18n::text("ui.4a966add2c0b"),root,true,true);});},Foldera::I18n::text("ui.c0fb30a4372f"),root,true,true);
}
void LibrarySession::renameFolder(qint64 root,const QString& relative,const QString& name,bool recordUndo) {enqueue([root,relative,name](Catalog& worker,const FileTask&){return FileOperations(worker).renameDirectory(root,relative,name);},[this,root,relative,name,recordUndo](const QJsonObject& result){Q_UNUSED(name);if(recordUndo&&result.value("count").toInt()) {const auto next=result.value("new").toString();record(root,Foldera::I18n::text("ui.da2f8f756e74"),[this,root,next,relative]{renameFolder(root,next,QFileInfo(relative).fileName(),false);},[this,root,relative,next]{renameFolder(root,relative,QFileInfo(next).fileName(),false);});}},Foldera::I18n::text("ui.da2f8f756e74"),root);}
}
