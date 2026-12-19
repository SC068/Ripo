#pragma once
#include "native.h"
#include <QtCore/QJsonObject>
#include <QtGui/QIcon>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QPushButton>
#include <QtGui/QFont>
#include <QtGui/QPainter>
#include <functional>
namespace Foldera {
class FOLDERA_API Theme {
public:
    enum class Role { Primary, Secondary, Quiet, Brand, CompactIcon, TagRemove, AddTag, WindowTitle, PageTitle, SectionTitle, Strong, Body, BodyMuted, Caption, CaptionMuted, Error, Warning, Transparent, Popup, Panel, Card, SoftCard, Divider, StepBadge, InlineEditor, Breadcrumb, Gallery, PreviewArrow, Code, TagChip, CompactSecondary, IconGrid, MediaControls, MediaPlay, MediaOverlay, MediaStatus, MediaMessage, DownloadProgress, SelectionList };
    enum class Font { Body, Caption, Small, Section, Title, Score=6 };
    static int fontSize(const QString& group);
    static void style(QWidget* widget,Role role);
    static void state(QWidget* widget,const char* name,bool enabled);
    static void paintInsertionIndicator(QPainter& painter,const QPointF& from,const QPointF& to);
    static void paintDropTarget(QPainter& painter,const QRectF& rect);
    static int metric(const QString& name);
    static QRect galleryFavoriteRect(const QRect& card,bool pure);
    static QFont font(Font role,int displayWidth=0,bool compact=false);
    static QPushButton* button(const QString& text={},QWidget* parent=nullptr,Role role=Role::Secondary);
    static void swatch(QPushButton* button,const QColor& color);
    static QList<QPair<QString,QString>> colorPresets(const QString& name);
    static QString paragraph(const QString& text);
    static QJsonObject data();
    static QJsonObject colors();
    static QString color(const QString& name);
    static void apply(bool light);
    static void setIcon(QAbstractButton* button,const QString& name,const QString& token="muted",int size=19);
    static QIcon icon(const QString& name,const QString& color={},int size=20);
    static QStringList folderIconIds();
    static QIcon folderIcon(const QString& id={},const QString& color={},int size=20);
    static QToolButton* tool(const QString& name,const QString& hint,QWidget* parent,const std::function<void()>& action);
    static QString humanSize(qint64 value);
};
}
