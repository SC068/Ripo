#include "media_metadata.h"
#include "library.h"
#include <QtCore/QDir>
#include <QtCore/QCryptographicHash>
#include <QtCore/QRegularExpression>
#include "image_algorithms.h"
#include "dds_image.h"
#include "avif_image.h"
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QDataStream>
#include <QtCore/QJsonArray>
#include <QtCore/QSaveFile>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>
#include <algorithm>
#include <limits>
namespace Foldera {
namespace {
QString videoCoverPath(const QString& source) {
    const QFileInfo file(source);const auto directory=file.absoluteDir();
    if(directory.dirName()=="images"&&QRegularExpression("^[0-9a-f]{32}$").match(file.completeBaseName()).hasMatch()) {
        const auto base=QFileInfo(directory.absolutePath()).absolutePath();
        const auto cover=base+"/metadata/"+file.completeBaseName()+".cover.webp";
        if(QFileInfo::exists(base+"/library.json")&&within(cover,base))return cover;
    }
    const auto key=QCryptographicHash::hash(file.fileName().toUtf8(),QCryptographicHash::Sha256).toHex();
    const auto cover=directory.filePath(".cache/video-covers/"+QString::fromLatin1(key)+".webp");
    return within(cover,directory.absolutePath())?cover:QString();
}
QImage videoCover(const QString& source) {
    QImageReader reader(videoCoverPath(source));reader.setAutoTransform(true);const auto size=reader.size();
    if(!size.isValid()||quint64(size.width())*size.height()>180000000)return {};
    reader.setScaledSize(size.scaled(720,720,Qt::KeepAspectRatio));return reader.read();
}
}
bool saveVideoCover(Catalog& catalog,const QJsonObject& row,const QString& coverFile) {
    if(row.value("kind")!="video")return false;
    const auto image=readThumbnailLayer(coverFile,"image",720);if(image.isNull())return false;
    const auto source=catalog.pathFor(row),cover=videoCoverPath(source);
    if(cover.isEmpty()||!QDir().mkpath(QFileInfo(cover).absolutePath()))return false;
    QSaveFile output(cover);if(!output.open(QIODevice::WriteOnly)||!image.save(&output,"WEBP",90)||!output.commit())return false;
    const auto key=QString::number(row.value("root_id").toInteger())+'/'+row.value("rel_path").toString()+'/'+QString::number(row.value("mtime_ns").toInteger())+'/'+QString::number(row.value("size").toInteger());
    const auto name="video-cover-v2-"+QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256).toHex())+".webp";
    const auto info=inspectMedia(source,QDir(catalog.dataDirectory).filePath("thumbs/"+name),"video");
    if(info.value("thumb").toString().isEmpty())return false;
    catalog.execute("UPDATE assets SET width=?,height=?,thumb=? WHERE id=? AND mtime_ns=? AND size=?",{info.value("width"),info.value("height"),name,row.value("id"),row.value("mtime_ns"),row.value("size")});catalog.commit();return true;
}
QImage readCompositePsd(const QString& source,QSize* size,bool dimensionsOnly) {
    QFile file(source);if(!file.open(QIODevice::ReadOnly)) return {};QDataStream stream(&file);stream.setByteOrder(QDataStream::BigEndian);char signature[4];if(stream.readRawData(signature,4)!=4||QByteArray(signature,4)!="8BPS") return {};quint16 version,channels,depth,mode;quint32 height,width;stream>>version;if(version!=1&&version!=2) return {};if(!file.seek(12)) return {};stream>>channels>>height>>width>>depth>>mode;if(stream.status()!=QDataStream::Ok||!width||!height||width>300000||height>300000||!channels||channels>56) return {};if(size) *size=QSize(int(width),int(height));if(dimensionsOnly) return {};
    if(quint64(width)*height>180000000||depth!=8||(mode!=1&&mode!=3&&mode!=4)) return {};const int colors=mode==1?1:mode==3?3:4;if(channels<colors) return {};
    for(int section=0;section<3;++section) {quint64 length=0;if(section==2&&version==2) stream>>length;else {quint32 small;stream>>small;length=small;}if(stream.status()!=QDataStream::Ok||length>quint64(file.size()-file.pos())||!file.seek(file.pos()+qint64(length))) return {};}
    quint16 compression;stream>>compression;if(compression>1) return {};const quint64 planeSize=quint64(width)*height;if(planeSize*channels>quint64(std::numeric_limits<int>::max())) return {};QByteArray planes(qsizetype(planeSize*channels),Qt::Uninitialized);
    if(compression==0) {if(file.read(planes.data(),planes.size())!=planes.size()) return {};}
    else {
        QList<quint32> lengths;lengths.reserve(qsizetype(height)*channels);for(quint64 i=0;i<quint64(height)*channels;++i) {quint32 length;if(version==2) stream>>length;else {quint16 shortLength;stream>>shortLength;length=shortLength;}if(stream.status()!=QDataStream::Ok) return {};lengths.append(length);}
        for(qsizetype row=0;row<lengths.size();++row) {const auto length=lengths[row];if(length>quint64(file.size()-file.pos())) return {};const auto packed=file.read(length);qsizetype input=0,output=0;auto* target=reinterpret_cast<uchar*>(planes.data())+quint64(row)*width;
            while(input<packed.size()&&output<width) {const auto control=qint8(packed[input++]);if(control>=0) {const int count=int(control)+1;if(input+count>packed.size()||output+count>width) return {};std::copy_n(reinterpret_cast<const uchar*>(packed.constData()+input),count,target+output);input+=count;output+=count;}else if(control!=-128) {const int count=1-int(control);if(input>=packed.size()||output+count>width) return {};std::fill_n(target+output,count,uchar(packed[input++]));output+=count;}}if(output!=width) return {};
        }
    }
    QImage image(int(width),int(height),QImage::Format_RGBA8888);if(image.isNull()) return {};const auto* data=reinterpret_cast<const uchar*>(planes.constData());for(quint32 y=0;y<height;++y) {auto* line=image.scanLine(int(y));for(quint32 x=0;x<width;++x) {const auto i=quint64(y)*width+x;int r,g,b,a=255;if(mode==1) r=g=b=data[i];else if(mode==3) {r=data[i];g=data[planeSize+i];b=data[2*planeSize+i];}else {const int k=data[3*planeSize+i];r=data[i]*k/255;g=data[planeSize+i]*k/255;b=data[2*planeSize+i]*k/255;}if(channels>colors) a=data[planeSize*colors+i];line[x*4]=uchar(r);line[x*4+1]=uchar(g);line[x*4+2]=uchar(b);line[x*4+3]=uchar(a);}}return image;
}
QImage readThumbnailLayer(const QString& source,const QString& kind,int extent) {
    if(extent<=0||kind=="audio") return {};
    if(kind=="video") {auto image=videoCover(source);if(image.isNull())image=inspectVideo(source).poster;return image.scaled(extent,extent,Qt::KeepAspectRatio,Qt::SmoothTransformation);}
    QImage image;
    {
        QImageReader reader(source);reader.setAutoTransform(true);const auto size=reader.size();
        if(size.isValid()&&quint64(size.width())*size.height()>180000000) return {};
        if(size.isValid()&&(kind=="vector"||size.width()>extent||size.height()>extent)) reader.setScaledSize(size.scaled(extent,extent,Qt::KeepAspectRatio));
        image=reader.read();
        if(image.isNull()) {
            const auto ext=QFileInfo(source).suffix().toLower();
            if(ext=="psd"||ext=="psb") image=readCompositePsd(source);
            else if(ext=="dds") image=readDdsImage(source);
            else if(ext=="avif") image=readAvifImage(source);
        }
    }
    if(!image.isNull()&&(image.width()>extent||image.height()>extent)) image=image.scaled(extent,extent,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    return image;
}
QJsonObject inspectMedia(const QString& source,const QString& destination,const QString& kind,bool dimensionsOnly,bool efficient) {
    int width=0,height=0;QJsonArray palette;QString thumb;QImage image;
    if(kind=="video") {if(!dimensionsOnly)image=videoCover(source);const auto video=inspectVideo(source,!dimensionsOnly&&image.isNull());width=qMax(0,video.size.width());height=qMax(0,video.size.height());if(image.isNull())image=video.poster;}
    if(kind=="image"||kind=="design"||kind=="vector") {QImageReader reader(source);reader.setAutoTransform(true);auto size=reader.size();if(!size.isValid()&&(QFileInfo(source).suffix().compare("psd",Qt::CaseInsensitive)==0||QFileInfo(source).suffix().compare("psb",Qt::CaseInsensitive)==0)) {image=readCompositePsd(source,&size,dimensionsOnly);if(!image.isNull()) image=thumbnailImage(image,720);}if(!size.isValid()&&QFileInfo(source).suffix().compare("dds",Qt::CaseInsensitive)==0) {image=readDdsImage(source,&size,dimensionsOnly);if(!image.isNull()) image=thumbnailImage(image,720);}if(!size.isValid()&&QFileInfo(source).suffix().compare("avif",Qt::CaseInsensitive)==0) {image=readAvifImage(source,&size,dimensionsOnly);if(!image.isNull()) image=thumbnailImage(image,720);}if(size.isValid()) {width=size.width();height=size.height();if(reader.transformation().testFlag(QImageIOHandler::TransformationRotate90)) std::swap(width,height);if(!dimensionsOnly&&quint64(size.width())*size.height()<=180000000&&image.isNull()) {if(kind=="vector") reader.setScaledSize(size.scaled(720,720,Qt::KeepAspectRatio));else if(efficient) reader.setScaledSize(size.scaled(1440,1440,Qt::KeepAspectRatio));image=reader.read();if(kind!="vector") image=thumbnailImage(image,720);}}if(!dimensionsOnly&&!image.isNull()&&(kind=="image"||kind=="design")) palette=imagePalette(image);}
    if(!dimensionsOnly&&!image.isNull()) {QSaveFile output(destination);if(output.open(QIODevice::WriteOnly)&&image.save(&output,"WEBP",kind=="image"||kind=="design"?84:-1)&&output.commit()) thumb=QFileInfo(destination).fileName();}
    return {{"width",width},{"height",height},{"palette",palette},{"thumb",thumb}};
}
}
