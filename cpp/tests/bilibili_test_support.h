#pragma once
#include "bilibili.h"
#include "download_center.h"
#include <QtCore/QUrlQuery>
struct BiliFixture {
    QStringList calls;QString clip,cover;int transfers=0;std::function<void()> onTransfer;
    QJsonObject view{{"bvid","BV1xx411c7mD"},{"aid",170001},{"title",QString::fromUtf8("Video title")},{"pages",QJsonArray{QJsonObject{{"page",1},{"cid",101},{"part","First"}},QJsonObject{{"page",2},{"cid",202},{"part","Second"}}}},{"ugc_season",QJsonObject{{"id",999}}}};
    QJsonObject play{{"dash",QJsonObject{{"video",QJsonArray{QJsonObject{{"id",80},{"bandwidth",1000},{"codecs","avc1.640032"},{"baseUrl","https://test.bilivideo.com/video"}}}},{"audio",QJsonArray{QJsonObject{{"id",30280},{"bandwidth",100},{"codecs","mp4a.40.2"},{"baseUrl","https://test.bilivideo.com/audio"}}}}}}};
    Foldera::BiliResponse operator()(const QUrl& url,const QByteArray& cookie,const QString& destination,qint64,const Foldera::FileTask& task) {
        using namespace Foldera;task.check();calls.append(url.toString());QJsonObject data;
        if(!destination.isEmpty()){if(!cookie.isEmpty())throw Error("cookie leaked");++transfers;if(onTransfer)onTransfer();task.check();QFile::remove(destination);if(!QFile::copy(url.path()=="/cover.jpg"?cover:clip,destination))throw Error("fixture copy failed");task.transfer(QFileInfo(destination).size(),QFileInfo(destination).size());return {};}
        if(url.host()=="b23.tv")return {{},QUrl("https://www.bilibili.com/video/BV1xx411c7mD?p=2"),{}};
        if(url.path()=="/x/web-interface/view")data=view;
        else if(url.path()=="/x/web-interface/nav")data={{"wbi_img",QJsonObject{{"img_url","https://i0.hdslb.com/bfs/wbi/7cd084941338484aae1ad9425b84077c.png"},{"sub_url","https://i0.hdslb.com/bfs/wbi/4932caff0ff746eab6f01bf08b70ac45.png"}}}};
        else if(url.path()=="/x/player/wbi/playurl")data=play;
        else if(url.path()=="/x/player/wbi/v2")data={{"subtitle",QJsonObject{{"subtitles",QJsonArray{QJsonObject{{"lan","en"},{"lan_doc","English"},{"subtitle_url","https://i0.hdslb.com/subtitle"}}}}}}};
        else if(url.path()=="/subtitle")return {QJsonDocument(QJsonObject{{"body",QJsonArray{QJsonObject{{"from",0.1},{"to",3.6},{"content","Subtitle verification"}}}}}).toJson(),{}, {}};
        else if(url.path().contains("seasons_archives_list"))data={{"meta",QJsonObject{{"name","Collection"}}},{"archives",QJsonArray{QJsonObject{{"bvid","BV1xx411c7mD"},{"title","Episode"}}}},{"page",QJsonObject{{"total",1}}}};
        else throw Error("unexpected fixture endpoint");
        return {QJsonDocument(QJsonObject{{"code",0},{"data",data}}).toJson(),{}, {}};
    }
    Foldera::BiliTransport transport() {return [this](const QUrl& u,const QByteArray& c,const QString& d,qint64 n,const Foldera::FileTask& t){return (*this)(u,c,d,n,t);};}
};
