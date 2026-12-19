#pragma once
#include "native.h"
#include <QtCore/QJsonObject>
#include <QtCore/QMap>
#include <QtCore/QStringList>
#include <QtGui/QImage>
namespace Foldera {
inline QString mediaKind(const QString& extension) {
    const auto ext=extension.toLower();
    const QMap<QString,QStringList> kinds={
        {"image",{"jpg","jpeg","png","webp","gif","bmp","tif","tiff","ico","avif","heic","heif","tga","dds"}},
        {"vector",{"svg","svgz"}},{"design",{"psd","psb"}},
        {"video",{"mp4","m4v","mov","mkv","webm","avi","wmv","mpg","mpeg","ts","mts","m2ts","ogv"}},
        {"audio",{"mp3","wav","flac","m4a","aac","ogg","oga","opus","wma","aif","aiff","alac"}}};
    for(auto i=kinds.cbegin();i!=kinds.cend();++i) if(i.value().contains(ext)) return i.key();return {};
}
// Also filters old catalog entries without deleting their files or annotations.
inline QString supportedAssetCondition(const QString& prefix={}) {
    return prefix+"ext IN ('jpg','jpeg','png','webp','gif','bmp','tif','tiff','ico','avif','heic','heif','tga','dds','svg','svgz','psd','psb','mp4','m4v','mov','mkv','webm','avi','wmv','mpg','mpeg','ts','mts','m2ts','ogv','mp3','wav','flac','m4a','aac','ogg','oga','opus','wma','aif','aiff','alac')";
}
class Catalog;
FOLDERA_API bool saveVideoCover(Catalog& catalog,const QJsonObject& row,const QString& coverFile);
struct VideoMetadata {QImage poster;QSize size;qint64 duration=0;};
FOLDERA_API VideoMetadata inspectVideo(const QString& source,bool poster=true);
FOLDERA_API QJsonObject inspectMedia(const QString& source,const QString& destination,const QString& kind,bool dimensionsOnly=false,bool efficient=false);
FOLDERA_API QImage readThumbnailLayer(const QString& source,const QString& kind,int extent);
FOLDERA_API QImage readCompositePsd(const QString& source,QSize* size=nullptr,bool dimensionsOnly=false);
}
