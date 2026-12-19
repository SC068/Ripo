#include "ui_language.h"
#include "ui_theme.h"
#include "hover_animation.h"
#include <QtCore/QEvent>
#include <QtGui/QFocusEvent>
#include <QtGui/QHelpEvent>
#include <QtWidgets/QStyle>
#include <QtWidgets/QStylePainter>
#include <QtWidgets/QStyleOptionButton>
#include <QtWidgets/QMenu>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QGraphicsView>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonArray>
#include <QtGui/QPainter>
#include <QtGui/QPalette>
#include <QtGui/QPixmapCache>
#include <QtWidgets/QToolTip>
#include <QtSvg/QSvgRenderer>
#include <QtWidgets/QApplication>
namespace {
bool lightTheme = false;
class BreadcrumbButton final:public QPushButton {
public:using QPushButton::QPushButton;
protected:
    void paintEvent(QPaintEvent*) override {
        QStyleOptionButton option;initStyleOption(&option);
        const auto content=style()->subElementRect(QStyle::SE_PushButtonContents,&option,this);
        option.text=fontMetrics().elidedText(text(),Qt::ElideMiddle,qMax(0,content.width()));
        QStylePainter painter(this);painter.drawControl(QStyle::CE_PushButton,option);
    }
};
class UiEventFilter final : public QObject {
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if(event->type()==QEvent::ToolTip) {
            auto* widget=qobject_cast<QWidget*>(watched);const auto hint=watched->property("uiHoverHint").toString();
            if(widget&&!hint.isEmpty()) {qApp->setProperty("uiExplicitHoverHint",true);QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(),hint,widget);qApp->setProperty("uiExplicitHoverHint",false);}
            else QToolTip::hideText();event->accept();return true;
        }
        if(event->type()==QEvent::ToolTipChange) {
            if(auto* widget=qobject_cast<QWidget*>(watched);widget&&!widget->toolTip().isEmpty()) {widget->setToolTip({});return true;}
        }
        if(event->type()==QEvent::Polish) {
            if(auto* menu=qobject_cast<QMenu*>(watched);menu&&!menu->testAttribute(Qt::WA_TranslucentBackground)) {
                menu->setWindowFlags(menu->windowFlags()|Qt::FramelessWindowHint|Qt::NoDropShadowWindowHint);
                menu->setAttribute(Qt::WA_TranslucentBackground);menu->setAutoFillBackground(false);
            }
        }
        if(event->type()==QEvent::FocusIn) {
            if(auto* button=qobject_cast<QAbstractButton*>(watched)) {const auto reason=static_cast<QFocusEvent*>(event)->reason();const bool keyboard=reason==Qt::TabFocusReason||reason==Qt::BacktabFocusReason;if(button->property("keyboardFocus").toBool()!=keyboard) {button->setProperty("keyboardFocus",keyboard);button->style()->unpolish(button);button->style()->polish(button);}}
        }
        // Also suppress direct Qt tooltip windows, including implicit item hints.
        if(event->type()==QEvent::Show) {
            if(auto* widget=qobject_cast<QWidget*>(watched);widget&&widget->windowType()==Qt::ToolTip&&!qApp->property("uiExplicitHoverHint").toBool()) {widget->hide();return true;}
        }
        return QObject::eventFilter(watched, event);
    }
};
} // namespace
namespace Foldera {
QJsonObject Theme::data() {
    static auto result = [] {
        QFile file(":/foldera/theme.json");
        if (!file.open(QIODevice::ReadOnly))
            return QJsonObject();
        return QJsonDocument::fromJson(file.readAll()).object();
    }();
    return result;
}
QJsonObject Theme::colors() { return data().value(lightTheme ? "light" : "dark").toObject(); }
QString Theme::color(const QString &name) { return colors().value(name).toString(); }
void Theme::apply(bool light) {
    installHoverAnimations();
    static auto *uiEvents = new UiEventFilter(qApp);
    static const bool installed = [] {
        qApp->installEventFilter(uiEvents);
        return true;
    }();
    Q_UNUSED(installed);
    lightTheme = light;
    qApp->setFont(font(Font::Body));
    QPalette palette;
    for (const auto &pair : QList<QPair<QPalette::ColorRole, QString>>{{QPalette::Window, "bg"},
                                                                       {QPalette::WindowText, "text"},
                                                                       {QPalette::Base, "panel"},
                                                                       {QPalette::AlternateBase, "card"},
                                                                       {QPalette::Text, "text"},
                                                                       {QPalette::Button, "panel"},
                                                                       {QPalette::ButtonText, "text"},
                                                                       {QPalette::Highlight, "selected"},
                                                                       {QPalette::HighlightedText, "accent"},
                                                                       {QPalette::PlaceholderText, "muted"}})
        palette.setColor(pair.first, QColor(color(pair.second)));
    palette.setColor(QPalette::HighlightedText,QColor(color("selection_text")));
    qApp->setPalette(palette);
    QFile stylesheet(":/foldera/ui.qss");
    if(!stylesheet.open(QIODevice::ReadOnly)) qFatal("Shared UI stylesheet is missing");
    auto rules=QString::fromUtf8(stylesheet.readAll());
    const auto tokens=colors();for(auto it=tokens.begin();it!=tokens.end();++it) rules.replace("@"+it.key()+"@",it.value().toString());
    const auto metrics=data().value("metrics").toObject();for(auto it=metrics.begin();it!=metrics.end();++it) rules.replace("@"+it.key()+"@",QString::number(it.value().toInt()));
    const auto sizes=data().value("font_sizes").toObject();for(auto it=sizes.begin();it!=sizes.end();++it) rules.replace("@"+it.key()+"@",QString::number(fontSize(it.key())));
    qApp->setStyleSheet(rules);
    for(auto* widget:QApplication::allWidgets()) {
        if(auto* button=qobject_cast<QAbstractButton*>(widget);button&&!button->property("uiIconName").toString().isEmpty()) setIcon(button,button->property("uiIconName").toString(),button->property("uiIconToken").toString(),button->property("uiIconSize").toInt());
        if(auto* canvas=qobject_cast<QGraphicsView*>(widget);canvas&&canvas->property("uiCanvas").toBool()) canvas->setBackgroundBrush(QColor(color("canvas")));
        widget->updateGeometry();widget->update();
    }
}
QString Theme::paragraph(const QString& text) {return "<p style='margin:0;line-height:145%;'>"+text.toHtmlEscaped().replace("\n","<br>")+"</p>";}
void Theme::style(QWidget* widget,Role role) {
    static const char* names[]={"primary","secondary","quiet","brand","compactIcon","tagRemove","addTag","windowTitle","pageTitle","sectionTitle","strong","body","bodyMuted","caption","captionMuted","error","warning","transparent","popup","panel","card","softCard","divider","stepBadge","inlineEditor","breadcrumb","gallery","previewArrow","code","tagChip","compactSecondary","iconGrid","mediaControls","mediaPlay","mediaOverlay","mediaStatus","mediaMessage","downloadProgress","selectionList"};
    static_assert(sizeof(names)/sizeof(names[0])==static_cast<int>(Role::SelectionList)+1);
    widget->setProperty("uiRole",names[static_cast<int>(role)]);
    widget->style()->unpolish(widget);widget->style()->polish(widget);widget->updateGeometry();widget->update();
}
void Theme::state(QWidget* widget,const char* name,bool enabled) {
    widget->setProperty(name,enabled);widget->style()->unpolish(widget);widget->style()->polish(widget);widget->update();
}
void Theme::paintInsertionIndicator(QPainter& painter,const QPointF& from,const QPointF& to) {
    painter.setRenderHint(QPainter::Antialiasing);const QColor ink(color("accent"));painter.setPen(QPen(ink,2,Qt::SolidLine,Qt::RoundCap));painter.drawLine(from,to);painter.setPen(Qt::NoPen);painter.setBrush(ink);painter.drawEllipse(from,3,3);
}
void Theme::paintDropTarget(QPainter& painter,const QRectF& rect) {
    painter.setRenderHint(QPainter::Antialiasing);painter.setPen(QPen(QColor(color("accent")),2));painter.setBrush(QColor(color("drop_surface")));painter.drawRoundedRect(rect,metric("radius"),metric("radius"));
}
QRect Theme::galleryFavoriteRect(const QRect& card,bool pure) {
    const int size=metric("gallery_favorite_size"),inset=metric("gallery_favorite_inset");
    const QRect image(card.x()+6,card.y()+6,qMax(1,card.width()-12),qMax(1,card.height()-(pure?12:metric("gallery_caption_height"))));
    return {image.right()-inset-size+1,image.top()+inset,size,size};
}
int Theme::metric(const QString& name) {
    const auto metrics=data().value("metrics").toObject();const auto base=metrics.value(name).toInt();
    if(name=="gallery_title_height") return qMax(base,QFontMetrics(font(Font::Body)).height());
    if(name=="gallery_metadata_height") return qMax(base,QFontMetrics(font(Font::Small)).height());
    if(name=="gallery_caption_height") {
        const auto height=base+metric("gallery_title_height")-metrics.value("gallery_title_height").toInt()+metric("gallery_metadata_height")-metrics.value("gallery_metadata_height").toInt();
        return height;
    }
    return base;
}
int Theme::fontSize(const QString& group) {
    const auto spec=data().value("font_sizes").toObject().value(group).toObject();
    return spec.value("default").toInt();
}
QFont Theme::font(Font role,int displayWidth,bool compact) {
    const auto spec=data().value("fonts").toObject().value(QString::number(static_cast<int>(role))).toObject();
    int size=fontSize(spec.value("size").toString());
    if(role==Font::Score) size=compact?fontSize("font_18"):qBound(size,displayWidth*size/110,qMax(size,fontSize("font_44")));
    const auto family=spec.value("family_by_language").toObject().value(I18n::locale()).toString(spec.value("family").toString());
    QFont result(family);result.setPixelSize(size);result.setWeight(spec.value("bold").toBool()?QFont::DemiBold:QFont::Normal);return result;
}
QPushButton* Theme::button(const QString& text,QWidget* parent,Role role) {
    QPushButton* result=role==Role::Breadcrumb?new BreadcrumbButton(text,parent):new QPushButton(text,parent);style(result,role);return result;
}
void Theme::swatch(QPushButton* button,const QColor& color) {
    button->setProperty("uiSwatch",true);QPixmap pix(36,36);pix.setDevicePixelRatio(2);pix.fill(Qt::transparent);QPainter painter(&pix);painter.setRenderHint(QPainter::Antialiasing);painter.setPen(Qt::NoPen);painter.setBrush(color);painter.drawEllipse(QRectF(0,0,18,18));painter.end();button->setIcon(QIcon(pix));button->setIconSize({18,18});button->style()->unpolish(button);button->style()->polish(button);
}
QList<QPair<QString,QString>> Theme::colorPresets(const QString& name) {
    QList<QPair<QString,QString>> result;for(const auto& entry:data().value("color_presets").toObject().value(name).toArray()) {const auto pair=entry.toArray();result.append({pair[0].toString(),pair[1].toString()});}return result;
}
void Theme::setIcon(QAbstractButton* button,const QString& name,const QString& token,int size) {
    button->setProperty("uiIconName",name);button->setProperty("uiIconToken",token);button->setProperty("uiIconSize",size);button->setIcon(icon(name,color(token),size));
}
QIcon Theme::icon(const QString &name, const QString &custom, int size) {
    if (name == "brand")
        return QIcon(":/foldera/app-icon.png");
    const auto stroke = custom.isEmpty() ? color("muted") : custom;
    auto paths = data().value("paths").toObject();
    const auto body =
        paths.value(name == "star-filled" ? "star" : name).toString(paths.value("file").toString());
    const auto svg = QString("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"24\" height=\"24\" "
                             "viewBox=\"0 0 24 24\" fill=\"%1\" stroke=\"%2\" stroke-width=\"1.6\" "
                             "stroke-linecap=\"round\" stroke-linejoin=\"round\">%3</svg>")
                         .arg(name == "star-filled" ? stroke : "none", stroke, body)
                         .toUtf8();
    QPixmap pix(size * 2, size * 2);
    pix.fill(Qt::transparent);
    QPainter painter(&pix);
    QSvgRenderer(svg).render(&painter);
    painter.end();
    pix.setDevicePixelRatio(2);
    return QIcon(pix);
}
QStringList Theme::folderIconIds() {
    static const QStringList ids=[] {QFile file(":/foldera/folder-icons.json");file.open(QIODevice::ReadOnly);QStringList result;for(const auto& value:QJsonDocument::fromJson(file.readAll()).array())result.append(value.toString());return result;}();
    return ids;
}
QIcon Theme::folderIcon(const QString& id,const QString& custom,int size) {
    const auto ink=QColor(custom).isValid()?custom:color("muted");
    const int index=folderIconIds().indexOf(id);
    if(index<0)return icon("folder",ink,size);
    const auto key=QStringLiteral("folderGlyph:")+id+':'+ink+':'+QString::number(size);
    const auto stable=[](const QPixmap& pix){QIcon result(pix);result.addPixmap(pix,QIcon::Selected);result.addPixmap(pix,QIcon::Active);return result;};
    QPixmap pix;if(QPixmapCache::find(key,&pix))return stable(pix);
    static const QImage atlas(":/foldera/folder-icons.png");
    if(atlas.isNull())return icon("folder",ink,size);
    // Remove excess transparent atlas padding so custom glyphs match the folder outline.
    const int inset=metric("folder_icon_atlas_inset");
    const auto cell=atlas.copy((index%10)*100+inset,(index/10)*100+inset,100-2*inset,100-2*inset);
    pix=QPixmap::fromImage(cell).scaled(size*2,size*2,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    QPainter painter(&pix);painter.setCompositionMode(QPainter::CompositionMode_SourceIn);painter.fillRect(pix.rect(),QColor(ink));painter.end();pix.setDevicePixelRatio(2);
    QPixmapCache::insert(key,pix);return stable(pix);
}
QToolButton *Theme::tool(const QString &name, const QString &hint, QWidget *parent,
                         const std::function<void()> &action) {
    auto *button = new QToolButton(parent);
    setIcon(button,name);
    button->setIconSize(QSize(19, 19));
    button->setFixedSize(32, 32);
    button->setAccessibleName(hint);
    button->setFocusPolicy(Qt::StrongFocus);
    QObject::connect(button, &QToolButton::clicked, parent, [action] { action(); });
    return button;
}
QString Theme::humanSize(qint64 value) {
    double number = double(value);
    for (const auto &unit : {"B", "KB", "MB", "GB", "TB"}) {
        if (number < 1024 || QString(unit) == "TB")
            return QString::number(number, 'f', QString(unit) == "B" ? 0 : 1) + ' ' + unit;
        number /= 1024;
    }
    return {};
}
} // namespace Foldera
