#include "ui_language.h"
#include "native.h"
#include "ui_theme.h"
#include "library.h"
#include "hover_animation.h"
#include "thumbnail_transition.h"
#include <QtCore/QAbstractListModel>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QMimeData>
#include <QtCore/QUrl>
#include <QtCore/QFileInfo>
#include <QtCore/QDir>
#include <QtCore/QCache>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPixmap>
#include <QtGui/QIcon>
#include <QtWidgets/QStyleOptionViewItem>
#include <QtSvg/QSvgRenderer>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr int AssetRole=Qt::UserRole+1;
const QString AssetMime=QStringLiteral("application/x-foldera-assets");
const QString FolderMime=QStringLiteral("application/x-foldera-folders");
int rounded(double value) { return int(std::nearbyint(value)); }
QString humanSize(qint64 bytes) {
    double n=double(bytes); const QStringList units={"B","KB","MB","GB","TB"};
    for(int i=0;i<units.size();++i) {
        if(n<1024 || i==units.size()-1) return QString::number(n,'f',i?1:0)+" "+units[i];
        n/=1024;
    }
    return {};
}
QVector<QVariantMap> records(const QJsonArray& list) {
    QVector<QVariantMap> rows; rows.reserve(list.size());
    for(const auto& entry:list) rows.push_back(entry.toObject().toVariantMap());
    return rows;
}
class AssetModel final:public QAbstractListModel {
public:
    QVector<QVariantMap> rows;
    int rowCount(const QModelIndex& parent={}) const override {return parent.isValid()?0:int(rows.size());}
    QVariant data(const QModelIndex& index,int role) const override {
        if(!index.isValid() || index.row()<0 || index.row()>=rows.size()) return {};
        const auto& row=rows[index.row()];
        if(role==AssetRole) return row;
        if(role==Qt::DisplayRole) return row.value("name");

        return {};
    }
    Qt::ItemFlags flags(const QModelIndex& i) const override {return i.isValid()?Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsDragEnabled:Qt::NoItemFlags;}
    QStringList mimeTypes() const override {return {AssetMime,"text/uri-list"};}
    QMimeData* mimeData(const QModelIndexList& indices) const override {
        auto* mime=new QMimeData; QList<int> selected;
        for(const auto& i:indices) if(i.isValid() && i.row()<rows.size() && !selected.contains(i.row())) selected.append(i.row());
        std::sort(selected.begin(),selected.end());
        int folders=0; for(int i:selected) folders+=rows[i].value("is_folder").toBool()?1:0;
        if(folders) {
            if(folders!=selected.size()) return mime;
            QJsonArray list;for(int i:selected) list.append(QJsonObject::fromVariantMap(rows[i]));
            mime->setData(FolderMime,QJsonDocument(list).toJson(QJsonDocument::Compact));return mime;
        }
        QJsonArray ids; QList<QUrl> urls;
        for(int i:selected) {
            ids.append(QJsonValue::fromVariant(rows[i].value("id")));
            urls.append(QUrl::fromLocalFile(rows[i].value("root_path").toString()+"/"+(rows[i].value("storage_path").toString().isEmpty()?rows[i].value("rel_path").toString():rows[i].value("storage_path").toString())));
        }
        mime->setData(AssetMime,QJsonDocument(ids).toJson(QJsonDocument::Compact));mime->setUrls(urls);return mime;
    }
    Qt::DropActions supportedDragActions() const override {return Qt::CopyAction;}
    bool update(int i,const QJsonObject& record) {if(i<0||i>=rows.size()) return false;rows[i]=record.toVariantMap();emit dataChanged(index(i,0),index(i,0));return true;}
    void begin(){beginResetModel();}
    void end(){endResetModel();}
};
struct Gallery {
    QSet<qint64> aiBadges;
    QVector<QVariantMap> rows;
    const Foldera::Rows* boundRows=nullptr;
    int count() const {return boundRows?boundRows->size():rows.size();}
    QVariantMap record(int i) const {return boundRows?(*boundRows)[i].toVariantMap():rows[i];}
    QMap<QString,QString> colors,paths;
    bool pure=false;
    QCache<QString,QPixmap> icons{256};
    QCache<QString,QPixmap> scaledImages{64*1024};
    QColor color(const QString& name) const {return QColor(colors.value(name,Foldera::Theme::color(name)));}
    QPixmap icon(const QString& name,const QString& stroke,int size) {
        const QString key=name+stroke+QString::number(size);
        if(const auto* cached=icons.object(key)) return *cached;
        const auto svg=QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' width='24' height='24' viewBox='0 0 24 24' fill='%3' stroke='%1' stroke-width='1.6' stroke-linecap='round' stroke-linejoin='round'>%2</svg>").arg(stroke,paths.value(name=="heart-filled"?"heart":name,paths.value("file")),name=="heart-filled"?stroke:QStringLiteral("none"));
        QSvgRenderer renderer(svg.toUtf8());QPixmap pix(size*2,size*2);pix.fill(Qt::transparent);QPainter painter(&pix);renderer.render(&painter);painter.end();pix.setDevicePixelRatio(2);
        icons.insert(key,new QPixmap(pix));return pix;
    }
    void paintIcon(QPainter& p,const QString& name,const QString& stroke,int size,const QRect& rect) {QIcon(icon(name,stroke,size)).paint(&p,rect);}
    QRect imageRect(const QRect& r,bool folder=false) const {
        const int caption=pure&&!folder?12:Foldera::Theme::metric("gallery_caption_height");
        return {r.x()+6,r.y()+6,std::max(1,r.width()-12),std::max(1,r.height()-caption)};
    }
    QRect titleRect(const QRect& r,bool folder=false) const {
        const auto im=imageRect(r,folder);
        return {im.x(),pure&&!folder?im.bottom()-22:im.bottom()+8,im.width(),pure&&!folder?22:Foldera::Theme::metric("gallery_title_height")};
    }
    QPixmap scaled(const QPixmap& pix,const QSize& size,Qt::AspectRatioMode mode,qreal dpr=1) {
        const QSize pixels(qCeil(size.width()*dpr),qCeil(size.height()*dpr));
        const QString key=QString::number(pix.cacheKey())+":"+QString::number(pixels.width())+":"+QString::number(pixels.height())+":"+QString::number(dpr)+":"+QString::number(int(mode));
        if(const auto* cached=scaledImages.object(key)) return *cached;
        auto result=pix.scaled(pixels,mode,Qt::SmoothTransformation);result.setDevicePixelRatio(dpr);
        const auto kb=std::min<qint64>(std::numeric_limits<int>::max(),std::max<qint64>(1,qint64(result.width())*result.height()*4/1024));
        scaledImages.insert(key,new QPixmap(result),int(kb));return result;
    }
    void folderPreviews(QPainter& p,const QRect& rect,const QVector<QPixmap>& pictures,const QString& stroke,const QString& glyph,const QList<qreal>& appearances={}) {
        const auto area=QRectF(rect).adjusted(4,4,-4,-4);const double w=area.width()*.76,h=area.height()*.74;const int radius=5;
        struct Layer{int index;double dx,dy,angle;};
        for(const auto layer:{Layer{2,.055,-.065,8},Layer{1,-.045,-.035,-6},Layer{0,0,.055,0}}) {
            if(layer.index>=pictures.size()) continue;
            p.save();p.setOpacity(p.opacity()*(layer.index<appearances.size()?appearances[layer.index]:1));p.translate(area.center().x()+layer.dx*area.width(),area.center().y()+layer.dy*area.height());p.rotate(layer.angle);
            const QRectF paper(-w/2,-h/2,w,h);p.setPen(Qt::NoPen);p.setBrush(color("shadow"));p.drawRoundedRect(paper.translated(1,3),radius,radius);
            p.setPen(QPen(color("preview_line"),1));p.setBrush(color("card"));p.drawRoundedRect(paper,radius,radius);
            const auto im=paper.adjusted(2,2,-2,-2);QPainterPath clip;clip.addRoundedRect(im,std::max(1,radius-1),std::max(1,radius-1));p.setClipPath(clip);
            const auto pix=scaled(pictures[layer.index],im.size().toSize(),Qt::KeepAspectRatio,p.device()->devicePixelRatioF());
            p.drawPixmap(rounded(im.center().x()-pix.deviceIndependentSize().width()/2.0),rounded(im.center().y()-pix.deviceIndependentSize().height()/2.0),pix);p.restore();
        }
        const int size=24;const QRect badge(rect.right()-size-5,rect.bottom()-size-4,size+2,size+2);
        p.setPen(Qt::NoPen);p.setBrush(color("card"));p.drawRoundedRect(badge.adjusted(-3,-3,3,3),4,4);Foldera::Theme::folderIcon(glyph,stroke,size).paint(&p,badge);
    }
    void paint(QPainter& p,const QStyleOptionViewItem& option,int index,const QPixmap* pix,const QVector<QPixmap>& previews) {
        if(index<0 || index>=count()) return;
        const auto* transition=option.type==Foldera::ThumbnailStyleOption::TransitionType?static_cast<const Foldera::ThumbnailStyleOption*>(&option):nullptr;
        const auto row=record(index);const bool folder=row.value("is_folder").toBool();const QString kind=row.value("kind").toString(),ext=row.value("ext").toString().toUpper();
        p.save();p.setRenderHint(QPainter::Antialiasing);
        const bool selected=option.state.testFlag(QStyle::State_Selected);
        const bool aiKnown=!folder&&row.value("ai_score").isValid()&&!row.value("ai_score").isNull()&&row.value("ai_mtime_ns").toLongLong()==row.value("mtime_ns").toLongLong()&&row.value("ai_size").toLongLong()==row.value("size").toLongLong();
        const double aiScore=row.value("ai_score").toDouble();const bool aiHigh=aiKnown&&aiScore>.6;const auto selectionInk=aiHigh?color("danger"):color("accent");
        const qreal hover=option.widget?Foldera::itemHoverProgress(option.widget,option.index):(option.state.testFlag(QStyle::State_MouseOver)?1.0:0.0);
        const auto rect=option.rect.adjusted(4,4,-4,-4);p.setPen(QPen(selected?selectionInk:color("bg"),1));p.setBrush(selected&&aiHigh?color("danger_surface"):color(selected?"selected":"bg"));
        const auto image=imageRect(option.rect,folder),title=titleRect(option.rect,folder);p.setPen(Qt::NoPen);p.setBrush(color("card"));p.drawRoundedRect(image,5,5);
        if(!previews.empty()) folderPreviews(p,image,previews,row.value("color",colors.value("muted")).toString(),row.value("icon").toString(),transition?transition->previewAppearances:QList<qreal>());
        else if(pix && !pix->isNull()) {
            p.save();QPainterPath clip;clip.addRoundedRect(QRectF(image),5,5);p.setClipPath(clip);
            const auto mode=Qt::KeepAspectRatio;
            const auto dpr=p.device()->devicePixelRatioF();const auto scaledPix=scaled(*pix,image.size(),mode,dpr);
            if(transition) p.setOpacity(p.opacity()*transition->appearance);
            if(transition&&!transition->previous.isNull()&&transition->mix<1) {
                const auto previous=scaled(transition->previous,image.size(),mode,dpr);
                QPixmap blend(QSize(qCeil(image.width()*dpr),qCeil(image.height()*dpr)));blend.setDevicePixelRatio(dpr);blend.fill(Qt::transparent);
                QPainter mix(&blend);const QPointF center(image.width()/2.0,image.height()/2.0);
                mix.setOpacity(1-transition->mix);mix.drawPixmap(center-QPointF(previous.deviceIndependentSize().width()/2,previous.deviceIndependentSize().height()/2),previous);
                mix.setCompositionMode(QPainter::CompositionMode_Plus);mix.setOpacity(1);mix.drawPixmap(center-QPointF(scaledPix.deviceIndependentSize().width()/2,scaledPix.deviceIndependentSize().height()/2),Foldera::opacityPixmap(scaledPix,transition->mix));mix.end();
                p.drawPixmap(image.topLeft(),blend);
            } else p.drawPixmap(QRectF(image).center()-QPointF(scaledPix.deviceIndependentSize().width()/2,scaledPix.deviceIndependentSize().height()/2),scaledPix);
            p.restore();
        } else if(kind!="image" && kind!="vector" && kind!="design") {
            const int extent=42;
            if(folder)Foldera::Theme::folderIcon(row.value("icon").toString(),row.value("color").toString(),extent).paint(&p,QRect(image.center().x()-extent/2,image.center().y()-extent/2,extent,extent));
            else paintIcon(p,kind=="video"?"video":kind=="audio"?"audio":"file",row.value("color",colors.value("muted")).toString(),extent,QRect(image.center().x()-extent/2,image.center().y()-extent/2,extent,extent));
            if(!folder) {p.setPen(color("muted"));p.setFont(Foldera::Theme::font(Foldera::Theme::Font::Caption));p.drawText(image.adjusted(0,52,0,0),Qt::AlignCenter,ext.isEmpty()?"FILE":ext);}
        }
        if(kind=="video"&&pix&&!pix->isNull()) {
            const QRect badge(image.left()+7,image.bottom()-27,28,21);p.setPen(Qt::NoPen);p.setBrush(color("overlay"));p.drawRoundedRect(badge,5,5);
            paintIcon(p,"play",color("overlay_text").name(),14,badge.adjusted(7,3,-7,-3));
        }
        if(!selected&&hover>0) {auto ink=color("accent");ink.setAlphaF(hover*.8);p.setPen(QPen(ink,1.5));p.setBrush(Qt::NoBrush);p.drawRoundedRect(QRectF(image).adjusted(-1,-1,1,1),6,6);}
        if(selected) {p.setPen(QPen(selectionInk,3));p.setBrush(Qt::NoBrush);p.drawRoundedRect(image.adjusted(-2,-2,2,2),6,6);}
        p.setFont(Foldera::Theme::font(Foldera::Theme::Font::Body));p.setPen(color("text"));const bool caption=!pure||folder;
        const auto name=row.value("name").toString();
        if(caption) p.drawText(title,Qt::AlignVCenter,p.fontMetrics().elidedText(folder?name:QFileInfo(name).completeBaseName(),Qt::ElideMiddle,title.width()));
        p.setPen(color("muted"));p.setFont(Foldera::Theme::font(Foldera::Theme::Font::Small));
        auto meta=(row.value("width").toInt()?QStringLiteral("%1 × %2").arg(row.value("width").toInt()).arg(row.value("height").toInt()):ext)+"  "+ext;
        if(kind=="audio") meta=Foldera::I18n::text("audio.kind")+" · "+ext;
        if(folder) meta=Foldera::I18n::text("ui.7c7802d8adae");
        if(caption) p.drawText(QRect(title.x(),title.bottom()+1,title.width(),Foldera::Theme::metric("gallery_metadata_height")),Qt::AlignVCenter,meta);
        const qreal favoriteHover=transition?transition->favoriteHover:0;const bool favoritePressed=transition&&transition->favoritePressed;
        if(!folder && (row.value("favorite").toBool()||hover>0||favoriteHover>0||favoritePressed)) {
            const bool favorite=row.value("favorite").toBool();
            p.save();p.setOpacity(p.opacity()*(favorite||favoritePressed?1.0:qMax(hover,favoriteHover))*(option.state.testFlag(QStyle::State_Enabled)?1.0:.4));
            const auto badge=Foldera::Theme::galleryFavoriteRect(option.rect,pure);const auto radius=Foldera::Theme::metric("radius"),padding=Foldera::Theme::metric("gallery_favorite_padding");
            p.setPen(Qt::NoPen);p.setBrush(color(favoritePressed?"overlay_pressed":"overlay"));p.drawRoundedRect(badge,radius,radius);
            if(favoriteHover>0&&!favoritePressed) {p.save();p.setOpacity(p.opacity()*favoriteHover);p.setBrush(color("overlay_hover"));p.drawRoundedRect(badge,radius,radius);p.restore();}
            auto ink=color(favorite||favoriteHover>0||favoritePressed?"favorite":"overlay_muted");
            if(favoriteHover>0||favoritePressed) {auto edge=ink;edge.setAlphaF(favoritePressed?.8:favoriteHover*.7);p.setPen(QPen(edge,1));p.setBrush(Qt::NoBrush);p.drawRoundedRect(QRectF(badge).adjusted(.5,.5,-.5,-.5),radius,radius);}
            const int inset=padding+(favoritePressed?1:0);paintIcon(p,favorite?"heart-filled":"heart",ink.name(),badge.width()-2*inset,badge.adjusted(inset,inset,-inset,-inset));p.restore();
        }
        if(row.value("rating").toInt()) {p.setFont(Foldera::Theme::font(Foldera::Theme::Font::Small));p.setPen(color("rating"));p.drawText(QRect(image.x()+8,image.y()+7,75,qMax(18,p.fontMetrics().height())),Qt::AlignLeft,QString(row.value("rating").toInt(),QChar(0x2605)));}
        if(aiBadges.contains(row.value("id").toLongLong())&&aiKnown&&std::isfinite(aiScore)&&aiScore>=0&&aiScore<=1) {
            p.save();QFont font=Foldera::Theme::font(Foldera::Theme::Font::Small);p.setFont(font);
            const auto label=Foldera::I18n::text("ui.3cf0c8219f6a")+QString::number(aiScore*100,'f',1)+"%";const QFontMetrics metrics(font);const int width=qMin(image.width()-12,metrics.horizontalAdvance(label)+20),height=metrics.height()+8;
            const QRect badge=QRect(image.center().x()-width/2,image.bottom()-height-7,width,height);
            p.setPen(Qt::NoPen);p.setBrush(color("overlay"));p.drawRoundedRect(badge,7,7);p.setPen(aiHigh?color("overlay_danger"):color("overlay_text"));p.drawText(badge,Qt::AlignCenter,label);p.restore();
        }
        if(row.value("missing").toBool()) paintIcon(p,"warning",color("warning").name(),18,QRect(image.x()+7,image.bottom()-25,18,18));
        p.restore();
    }
};
}

extern "C" {
void* foldera_model_create() {return new AssetModel;}
void foldera_model_destroy(void* model) {delete static_cast<AssetModel*>(model);}
int foldera_model_set(void* model,const char* json) {
    QJsonParseError error;auto doc=QJsonDocument::fromJson(json,&error);if(error.error!=QJsonParseError::NoError || !doc.isArray()) return 0;
    auto* m=static_cast<AssetModel*>(model);m->begin();m->rows=records(doc.array());m->end();return 1;
}
int foldera_model_update(void* model,int row,const char* json) {QJsonParseError error;const auto doc=QJsonDocument::fromJson(json,&error);if(error.error!=QJsonParseError::NoError||!doc.isObject()) return 0;return static_cast<AssetModel*>(model)->update(row,doc.object());}
void foldera_model_begin(void* model) {static_cast<AssetModel*>(model)->begin();}
int foldera_model_end(void* model,const char* json) {
    QJsonParseError error;auto doc=QJsonDocument::fromJson(json,&error);auto* m=static_cast<AssetModel*>(model);
    if(error.error==QJsonParseError::NoError && doc.isArray()) m->rows=records(doc.array());m->end();return error.error==QJsonParseError::NoError && doc.isArray();
}
void* foldera_gallery_create() {return new Gallery;}
void foldera_gallery_destroy(void* gallery) {delete static_cast<Gallery*>(gallery);}
void foldera_gallery_bind_rows(void* gallery,const void* rows) {static_cast<Gallery*>(gallery)->boundRows=static_cast<const Foldera::Rows*>(rows);}
int foldera_gallery_update(void* gallery,int row,const char* json) {
    if(static_cast<Gallery*>(gallery)->boundRows) return 1;
    auto& rows=static_cast<Gallery*>(gallery)->rows;if(row<0||row>=rows.size()) return 0;
    const auto doc=QJsonDocument::fromJson(json);if(!doc.isObject()) return 0;
    rows[row]=doc.object().toVariantMap();return 1;
}
int foldera_gallery_configure(void* gallery,const char* json) {
    QJsonParseError error;const auto doc=QJsonDocument::fromJson(json,&error);if(error.error!=QJsonParseError::NoError || !doc.isObject()) return 0;
    const auto obj=doc.object();auto& g=*static_cast<Gallery*>(gallery);
    if(obj.contains("ai_badges")) {g.aiBadges.clear();for(const auto& id:obj.value("ai_badges").toArray()) g.aiBadges.insert(id.toInteger());}
    if(obj.contains("rows")) {g.boundRows=nullptr;g.rows=records(obj.value("rows").toArray());}
    const auto map=[](const QJsonObject& o){QMap<QString,QString> result;for(auto i=o.begin();i!=o.end();++i) result[i.key()]=i.value().toString();return result;};
    if(obj.contains("colors")) {g.colors=map(obj.value("colors").toObject());g.icons.clear();}
    if(obj.contains("paths")) {g.paths=map(obj.value("paths").toObject());g.icons.clear();}
    g.pure=obj.value("pure_mode").toBool();return 1;
}
int foldera_gallery_layout(void* gallery,int width,int cardWidth,int pureMode,int* sizes,int capacity) {
    const auto& g=*static_cast<Gallery*>(gallery);const int countRows=g.count();if(capacity<countRows*2 || !sizes) return -1;
    width=std::max(1,width);const double target=std::max(40.0,cardWidth*.75);constexpr int gap=12;
    QVector<double> ratios;ratios.reserve(countRows);
    auto value=[&](int i,const QString& key) -> QVariant {return g.boundRows?(*g.boundRows)[i].value(key).toVariant():g.rows[i].value(key);};
    for(int i=0;i<countRows;++i) {const auto w=value(i,"width").toDouble(),h=value(i,"height").toDouble();ratios.push_back(w&&h&&!value(i,"is_folder").toBool()?w/h:4.0/3.0);}
    qsizetype start=0;
    while(start<countRows) {
        auto end=start;double total=0;
        while(end<countRows) {
            const double candidate=total+ratios[end],height=std::max(1.0,double(width-gap*(end-start+1)))/candidate;
            if(end>start && height<target) {const double previous=std::max(1.0,double(width-gap*(end-start)))/total;if(std::abs(previous-target)<std::abs(height-target)) break;}
            total=candidate;++end;if(height<=target) break;
        }
        const auto count=end-start;double height=std::max(1.0,(width-count*gap)/total);if(end==countRows) height=std::min(target,height);
        const int imageHeight=std::max(1,rounded(height));int remaining=width;
        for(auto i=start;i<end;++i) {int w=std::max(gap+1,rounded(ratios[i]*height)+gap);if(i==end-1&&height!=target) w=std::max(gap+1,remaining);w=std::min(width,w);const int caption=pureMode&&!value(i,"is_folder").toBool()?12:Foldera::Theme::metric("gallery_caption_height");sizes[2*i]=w;sizes[2*i+1]=imageHeight+caption;remaining-=w;}
        start=end;
    }
    return int(countRows);
}
void foldera_gallery_paint(void* gallery,void* painter,void* option,int row,void* pixmap,void** previews,int count) {
    QVector<QPixmap> pictures;for(int i=0;i<count;++i) if(previews[i]) pictures.append(*static_cast<QPixmap*>(previews[i]));
    static_cast<Gallery*>(gallery)->paint(*static_cast<QPainter*>(painter),*static_cast<QStyleOptionViewItem*>(option),row,static_cast<QPixmap*>(pixmap),pictures);
}
}
