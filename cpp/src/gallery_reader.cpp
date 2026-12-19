#include "gallery_reader.h"
#include "ui_language.h"
#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#ifdef Q_OS_WIN
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#endif
namespace Foldera {
GalleryReader::GalleryReader(QObject* parent,int timeoutMs):QObject(parent) {
    deadline.setSingleShot(true);deadline.setInterval(timeoutMs);
    connect(&deadline,&QTimer::timeout,this,[this] {fail(I18n::text("gallery.load_timeout"));});
}
GalleryReader::~GalleryReader() {cancel();}
void GalleryReader::cancel() {
    busy=false;deadline.stop();output.clear();
    if(!process)return;
    auto* old=process.data();process=nullptr;
    // Never wait for an abandoned SQLite query on the GUI thread.
    old->setParent(nullptr);
    connect(old,&QProcess::finished,old,&QObject::deleteLater);
    if(old->state()==QProcess::NotRunning)old->deleteLater();else old->kill();
}
void GalleryReader::fail(const QString& message) {
    if(!busy)return;
    const int id=requestId;cancel();emit finished(id,{},message);
}
void GalleryReader::ensureProcess() {
    if(process)return;
    auto* child=new QProcess(this);process=child;child->setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_WIN
    child->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags|=CREATE_NO_WINDOW;
    });
#endif
    connect(child,&QProcess::readyReadStandardError,this,[child] {child->readAllStandardError();});
    connect(child,&QProcess::readyReadStandardOutput,this,[this,child] {
        if(process!=child)return;
        output+=child->readAllStandardOutput();
        if(output.size()>256*1024*1024) {fail(I18n::text("gallery.load_failed"));return;}
        const auto end=output.indexOf('\n');if(end<0)return;
        QJsonParseError parse;const auto response=QJsonDocument::fromJson(output.left(end),&parse).object();output.remove(0,end+1);
        if(!busy||parse.error!=QJsonParseError::NoError||response.value("id").toInt()!=requestId) {fail(I18n::text("gallery.load_failed"));return;}
        const int id=requestId;deadline.stop();busy=false;
        if(!response.value("ok").toBool()) {emit finished(id,{},I18n::text("gallery.load_failed"));return;}
        Rows rows;for(const auto& row:response.value("rows").toArray())rows.append(row.toObject());
        emit finished(id,rows,{});
    });
    connect(child,&QProcess::errorOccurred,this,[this,child](QProcess::ProcessError) {if(process==child)fail(I18n::text("gallery.load_failed"));});
    connect(child,&QProcess::finished,this,[this,child] {
        if(process==child) {process=nullptr;if(busy)fail(I18n::text("gallery.load_failed"));}
        child->deleteLater();
    });
    child->start(QCoreApplication::applicationFilePath(),{"--gallery-reader"});
}
void GalleryReader::start(int id,const QJsonObject& request) {
    if(busy)cancel();
    requestId=id;busy=true;output.clear();deadline.start();ensureProcess();
    auto message=request;message["id"]=id;
    if(!process||!busy)return;
    process->write(QJsonDocument(message).toJson(QJsonDocument::Compact)+'\n');
}
bool GalleryReader::isWorker(int argc,char** argv) {return argc==2&&QByteArray(argv[1])=="--gallery-reader";}
int GalleryReader::runWorker(int argc,char** argv) {
    QCoreApplication app(argc,argv);QFile input,output;
#ifdef Q_OS_WIN
    const int in=_open_osfhandle(reinterpret_cast<intptr_t>(GetStdHandle(STD_INPUT_HANDLE)),_O_RDONLY|_O_BINARY);
    const int out=_open_osfhandle(reinterpret_cast<intptr_t>(GetStdHandle(STD_OUTPUT_HANDLE)),_O_WRONLY|_O_BINARY);
#else
    const int in=0,out=1;
#endif
    if(!input.open(in,QIODevice::ReadOnly,QFileDevice::AutoCloseHandle)||!output.open(out,QIODevice::WriteOnly,QFileDevice::AutoCloseHandle))return 1;
    while(true) {
        const auto line=input.readLine(256*1024*1024);if(line.isEmpty())break;
        QJsonParseError parse;const auto request=QJsonDocument::fromJson(line,&parse).object();
        if(parse.error!=QJsonParseError::NoError||request.isEmpty())return 2;
        QJsonObject response{{"id",request.value("id")},{"ok",false}};
        try {
            Catalog catalog(request.value("directory").toString(),Catalog::OpenMode::ReadOnly);
            auto filters=request.value("filters").toObject();filters["_basic"]=catalog.managed(filters.value("root_id").toInteger());
            const auto color=request.value("color").toString();
            const auto rows=request.value("folders_only").toBool()?catalog.displayFolders(filters,color):catalog.displayRows(filters,color);
            QJsonArray values;for(const auto& row:rows)values.append(row);response["rows"]=values;response["ok"]=true;
        } catch(const std::exception&) {}
        const auto bytes=QJsonDocument(response).toJson(QJsonDocument::Compact)+'\n';
        if(output.write(bytes)!=bytes.size()||!output.flush())return 3;
    }
    return 0;
}
}
