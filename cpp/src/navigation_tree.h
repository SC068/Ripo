#pragma once
#include "native.h"
#include <QtWidgets/QTreeWidget>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonArray>
#include <QtCore/QPersistentModelIndex>
namespace Foldera {
class FOLDERA_API FolderTree:public QTreeWidget {
    Q_OBJECT
public:
    explicit FolderTree(QWidget* parent=nullptr);
    static void setFolderIcon(QTreeWidgetItem* item,const QString& color={},const QString& icon={});
protected:
    void drawRow(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override;
};
class FOLDERA_API NavigationTree final:public FolderTree {
    Q_OBJECT
    QTreeWidgetItem* dropItem=nullptr;
    QJsonObject dropTarget;
    QJsonObject folderTarget(const QPoint& point,QTreeWidgetItem** anchor=nullptr) const;
    bool acceptsFolderDrop(const QJsonArray& folders,const QJsonObject& target) const;
public:
    explicit NavigationTree(QWidget* parent=nullptr);
    void fitCountColumn();
signals:
    void keyboardNavigationRequested(const QJsonObject& data,const QString& title);
    void foldersDropped(const QJsonArray& folders,const QJsonObject& target);
    void assetsDropped(const QJsonArray& ids,const QJsonObject& target);
    void externalDropped(const QStringList& paths,const QJsonObject& target);
protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void startDrag(Qt::DropActions actions) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
};
}
