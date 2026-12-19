#include "xiaohongshu.h"
#include "bilibili.h"
#include "clipboard_images.h"
#include "download_center.h"
#include "main_window.h"
#include "media_metadata.h"
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QDir>
#include <QtCore/QTimer>
#include <QtCore/QProcess>
#include <QtMultimedia/QMediaPlayer>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtGui/QImageReader>

namespace Foldera {
namespace {
bool xhsTracksValid(const QString& path,bool video,bool audio,const FileTask& task) {
    QMediaPlayer player;QEventLoop loop;QTimer deadline,cancellation;deadline.setSingleShot(true);
    QObject::connect(&deadline,&QTimer::timeout,&loop,&QEventLoop::quit);
    QObject::connect(&player,&QMediaPlayer::errorOccurred,&loop,&QEventLoop::quit);
    QObject::connect(&player,&QMediaPlayer::mediaStatusChanged,&loop,[&](QMediaPlayer::MediaStatus status){
        if(status==QMediaPlayer::LoadedMedia||status==QMediaPlayer::InvalidMedia)loop.quit();
    });
    cancellation.setInterval(80);QObject::connect(&cancellation,&QTimer::timeout,&loop,[&]{if(task.cancelled())loop.quit();});
    player.setSource(QUrl::fromLocalFile(path));deadline.start(6000);cancellation.start();loop.exec();
    const bool valid=(!video||player.hasVideo())&&(!audio||player.hasAudio())&&player.duration()>0;
    player.setSource({});task.check();return valid;
}
}
bool xhsMediaUrl(const QUrl& url) {
    const auto host=url.host().toLower();
    return url.isValid()&&url.scheme()=="https"&&url.userInfo().isEmpty()&&(url.port()==-1||url.port()==443)&&
        (host=="xhscdn.com"||host.endsWith(".xhscdn.com")||host=="xiaohongshu.com"||host.endsWith(".xiaohongshu.com"))&&
        url.toString().size()<=16384;
}
bool xhsNote(const QJsonObject& note) {
    const QUrl source(note.value("source").toString());
    const auto match=QRegularExpression("^/explore/([0-9a-f]{24})$").match(source.path());
    if(source.scheme()!="https"||source.host()!="www.xiaohongshu.com"||!source.userInfo().isEmpty()||
       (source.port()!=-1&&source.port()!=443)||source.toString().size()>16384||!match.hasMatch()||
       note.value("noteId").toString()!=match.captured(1)||
       !QStringList{"image","video"}.contains(note.value("type").toString())||note.value("title").toString().size()>2000)
        return false;
    const auto urls=note.value("urls").toArray();
    if(urls.isEmpty()||urls.size()>6)return false;
    for(const auto& url:urls)if(!url.isString()||!xhsMediaUrl(QUrl(url.toString())))return false;
    if(note.contains("audioUrls")) {
        const auto audio=note.value("audioUrls");
        if(note.value("type")!="video"||!audio.isArray()||audio.toArray().isEmpty()||audio.toArray().size()>6)return false;
        for(const auto& url:audio.toArray())if(!url.isString()||!xhsMediaUrl(QUrl(url.toString())))return false;
    }
    if(note.contains("coverUrl")&&(note.value("type")!="video"||!note.value("coverUrl").isString()||!xhsMediaUrl(QUrl(note.value("coverUrl").toString()))))return false;
    return true;
}
QUrl xhsRequest(const QUrl& url,const QString& destination,qint64 limit,const FileTask& task) {
    task.check();if(!xhsMediaUrl(url))throw Error(I18n::text("xhs.invalid"));
    QNetworkAccessManager manager;QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
    request.setRawHeader("User-Agent","Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/132.0.0.0 Safari/537.36");
    request.setRawHeader("Referer","https://www.xiaohongshu.com/");
    request.setTransferTimeout(30000);
    QFile output(destination);if(!output.open(QIODevice::WriteOnly|QIODevice::Truncate))throw Error(I18n::text("bili.disk_error"));
    auto* reply=manager.get(request);reply->setReadBufferSize(512*1024);
    QEventLoop loop;QTimer cancellation;QString failure;qint64 received=0;
    const auto drain=[&] {
        while(reply->bytesAvailable()>0) {
            const auto bytes=reply->read(256*1024);received+=bytes.size();
            if(received>limit){failure=I18n::text("xhs.too_large");reply->abort();return;}
            if(output.write(bytes)!=bytes.size()){failure=I18n::text("bili.disk_error");reply->abort();return;}
        }
    };
    QObject::connect(reply,&QNetworkReply::readyRead,&loop,drain);
    QObject::connect(reply,&QNetworkReply::downloadProgress,&loop,[&](qint64 done,qint64 total){task.transfer(done,total);});
    QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
    cancellation.setInterval(80);QObject::connect(&cancellation,&QTimer::timeout,&loop,[&]{if(task.cancelled())reply->abort();});
    cancellation.start();loop.exec();cancellation.stop();drain();task.check();
    if(!failure.isEmpty())throw Error(failure);
    const auto status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if(status>=300&&status<400) {
        const auto redirect=url.resolved(reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl());
        if(!xhsMediaUrl(redirect))throw Error(I18n::text("xhs.invalid"));
        return redirect;
    }
    if(status!=200||reply->error()!=QNetworkReply::NoError)throw Error(I18n::text("xhs.http").arg(status));
    if(!output.flush()||output.size()==0)throw Error(I18n::text("bili.disk_error"));
    return {};
}
QJsonObject downloadXiaohongshu(Catalog& catalog,const QJsonObject& note,qint64 root,const QString& folder,
                                const FileTask& task,XhsTransport transport) {
    if(!xhsNote(note))throw Error(I18n::text("xhs.invalid"));
    auto checkTarget=[&] {
        task.check();if(!folder.isEmpty()&&!catalog.folderPaths(root).contains(folder))throw Error(I18n::text("bili.target_missing"));
        if(catalog.managed(root))catalog.verifyOwned(root);
        const auto roots=catalog.roots();for(const auto& value:roots)if(value.value("id").toInteger()==root)return value.value("path").toString();
        throw Error(I18n::text("bili.target_missing"));
    };
    const auto base=checkTarget();const bool owned=catalog.managed(root),video=note.value("type")=="video";
    QTemporaryDir temp;if(!temp.isValid())throw Error(I18n::text("bili.disk_error"));
    const auto output=temp.filePath(video?"note.mp4":"note.image");
    task.phase(1);task.progress(I18n::text(video?"xhs.video":"xhs.image"));
    QString extension;
    const auto candidates=note.value("urls").toArray();
    for(int i=0;i<candidates.size();++i) {
        try {
            QUrl url(candidates[i].toString());bool complete=false;
            for(int redirects=0;redirects<5;++redirects) {
                if(!xhsMediaUrl(url))throw Error(I18n::text("xhs.invalid"));
                const auto redirect=transport(url,output,video?2LL*1024*1024*1024:32LL*1024*1024,task);
                if(redirect.isEmpty()){complete=true;break;}
                url=redirect;
            }
            if(!complete)throw Error(I18n::text("xhs.invalid"));
            task.check();
            if(video) {
                QFile file(output);if(!file.open(QIODevice::ReadOnly)||file.read(12).mid(4,4)!="ftyp")throw Error(I18n::text("xhs.unavailable"));file.close();
                const auto info=inspectVideo(output,false);
                if(!info.size.isValid()||info.duration<=0)throw Error(I18n::text("xhs.unavailable"));
                extension="mp4";
            } else {
                QImageReader reader(output);const auto size=reader.size();
                extension=QString::fromLatin1(reader.format()).toLower();
                if(extension=="jpeg")extension="jpg";
                if(!QStringList{"jpg","png","webp","avif","gif"}.contains(extension)||!size.isValid()||
                   quint64(size.width())*size.height()>180000000||!reader.canRead())throw Error(I18n::text("xhs.unavailable"));
                reader.setScaledSize(size.scaled(1440,1440,Qt::KeepAspectRatio));if(reader.read().isNull())throw Error(I18n::text("xhs.unavailable"));
            }
            break;
        } catch(...) {task.check();if(i==candidates.size()-1)throw;}
    }
    QString mediaFile=output;
    const auto audioUrls=note.value("audioUrls").toArray();
    if(!audioUrls.isEmpty()) {
        task.phase(2);task.progress(I18n::text("bili.audio_transfer"));
        const auto audioFile=temp.filePath("audio.m4a");
        for(int i=0;i<audioUrls.size();++i) {
            try {
                QUrl url(audioUrls[i].toString());bool complete=false;
                for(int redirect=0;redirect<5;++redirect) {
                    if(!xhsMediaUrl(url))throw Error(I18n::text("xhs.invalid"));
                    const auto next=transport(url,audioFile,2LL*1024*1024*1024,task);
                    if(next.isEmpty()){complete=true;break;}url=next;
                }
                if(!complete||QFileInfo(audioFile).size()<=0||!xhsTracksValid(audioFile,false,true,task))throw Error(I18n::text("xhs.unavailable"));
                break;
            }catch(...){task.check();if(i==audioUrls.size()-1)throw;}
        }
        task.check();task.phase(4);task.progress(I18n::text("xhs.muxing"));
        mediaFile=temp.filePath("merged.mp4");
        QProcess process;
#ifdef Q_OS_WIN
        process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){args->flags|=0x08000000;});
#endif
        process.setProcessChannelMode(QProcess::SeparateChannels);
        process.start(biliFfmpeg(),{"-hide_banner","-loglevel","error","-nostdin","-y",
            "-protocol_whitelist","file","-i",output,"-protocol_whitelist","file","-i",audioFile,
            "-map","0:v:0","-map","1:a:0","-c","copy","-map_metadata","-1","-map_chapters","-1",
            "-movflags","+faststart",mediaFile});
        if(!process.waitForStarted(10000))throw Error(I18n::text("bili.mux_error"));
        while(!process.waitForFinished(100)) {
            process.readAllStandardError();
            if(task.cancelled()){process.kill();process.waitForFinished(3000);task.check();}
        }
        task.check();
        if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0||QFileInfo(mediaFile).size()<=0)
            throw Error(I18n::text("bili.mux_error"));
        // Validate both tracks before committing one complete asset to the library.
        if(!xhsTracksValid(mediaFile,true,true,task))throw Error(I18n::text("bili.mux_error"));
    }
    const auto coverFile=temp.filePath("cover.image");bool hasCover=false;
    if(video&&note.contains("coverUrl")) {try {
        QUrl url(note.value("coverUrl").toString());auto quiet=task;quiet.transfer=[](qint64,qint64){};
        for(int redirects=0;redirects<5;++redirects) {
            if(!xhsMediaUrl(url))break;
            const auto next=transport(url,coverFile,16LL*1024*1024,quiet);
            if(next.isEmpty()){hasCover=true;break;}url=next;
        }
    }catch(const std::exception&){task.check();}}
    task.phase(4);task.progress(I18n::text("xhs.importing"));checkTarget();
    auto stem=note.value("title").toString().trimmed().left(100);
    stem.replace(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"),"_");
    while(stem.endsWith('.')||stem.endsWith(' '))stem.chop(1);
    if(stem.isEmpty())stem=note.value("noteId").toString();
    if(QRegularExpression("^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\\.|$)",QRegularExpression::CaseInsensitiveOption).match(stem).hasMatch())stem.prepend('_');
    QString name=stem+'.'+extension;
    auto logical=[&]{return (folder.isEmpty()?QString():folder+'/')+name;};
    for(int suffix=2;!catalog.query("SELECT 1 FROM assets WHERE root_id=? AND rel_path=?",{root,logical()}).isEmpty()||
        (!owned&&QFileInfo::exists(QDir(base).filePath(logical())));++suffix)name=stem+QString(" (%1).").arg(suffix)+extension;
    const auto finalFile=temp.filePath("download."+extension);if(!QFile::rename(mediaFile,finalFile))throw Error(I18n::text("bili.disk_error"));
    QJsonObject row;
    if(owned)row=catalog.ownFile(root,finalFile,logical(),note.value("source").toString());
    else {
        const auto mapped=QDir(base).filePath(logical());
        if(!QFile::copy(finalFile,mapped))throw Error(I18n::text("bili.disk_error"));
        try {row=ClipboardImages::indexExisting(catalog,mapped,base,root,note.value("source").toString(),{},logical());}
        catch(...){QFile::remove(mapped);throw;}
    }
    if(hasCover){try {saveVideoCover(catalog,row,coverFile);}catch(const std::exception&) {}}
    return {{"owned",owned},{"count",1},{"root_id",root},{"files",QJsonArray{QJsonObject{{"id",row.value("id")},{"path",catalog.pathFor(row)},{"size",row.value("size")},{"mtime_ns",row.value("mtime_ns")}}}},{"errors",QJsonArray()},{"directories",QJsonArray()}};
}
void MainWindow::downloadXiaohongshu(const QJsonObject& note,qint64 root,const QString& folder,
                                    const std::function<void(const QJsonObject&)>& completion) {
    if(!xhsNote(note))throw Error(I18n::text("xhs.invalid"));
    const auto job=downloads->add(note.value("title").toString(),currentLibrary().value("name").toString()+" / "+folder);
    const auto progress=downloads->task(job,{});
    session.enqueue([note,root,folder,progress](Catalog& catalog,const FileTask& original) {
        auto task=progress;task.cancelled=[original,progress]{return original.cancelled()||progress.cancelled();};
        task.progress=[original,progress](const QString& text){original.progress(text);progress.progress(text);};
        return Foldera::downloadXiaohongshu(catalog,note,root,folder,task);
    },[this,job,completion](const QJsonObject& result){downloads->finish(job);if(completion)completion(result);},
    I18n::text("xhs.downloading"),root,false,true,[this,job,completion](const QString& error){
        downloads->finish(job,error);if(completion)completion({{"count",0},{"failed",QJsonArray{QJsonObject{{"error",error}}}}});
    },true);
}
}
