#pragma once
#include "native.h"
#include <QtWidgets/QFrame>
#include <QtWidgets/QGraphicsView>
#include <QtWidgets/QLabel>
#include <atomic>
#include <memory>
namespace Foldera {
class FOLDERA_API QuickImagePreview final : public QFrame {
    Q_OBJECT
    QGraphicsView *canvas;
    QLabel *error;
    std::shared_ptr<std::atomic_bool> cancelled;
    int generation = 0;
  private slots:
    void failed(const QString &message);

  public:
    explicit QuickImagePreview(QWidget *parent);
    ~QuickImagePreview() override;
    void reposition();
    void showImage(const QString &path, const QString &thumbnail = {});
    void release();
};
} // namespace Foldera
