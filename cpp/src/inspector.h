#pragma once
#include "library.h"
#include <QtCore/QSettings>
#include <QtWidgets/QCompleter>
#include "workspace_widgets.h"
namespace Foldera {
class FOLDERA_API Inspector final:public QFrame {
    Q_OBJECT
    Catalog& catalog;
    QSettings settings;
    Rows rows;
    QJsonArray pendingIds;
    QString pendingNote;
    QJsonArray sourceIds;
    QString pendingSource;
    bool sourcePending=false;
    bool pending=false,building=false;
    QTimer noteTimer;
    QVBoxLayout* form;
    QLabel *preview,*name,*path;
    QPlainTextEdit* note;
    QLineEdit *tagInput,*source;
    QCompleter* tagCompleter;
    QStringList availableTagNames;
    void updateTagSuggestions(bool reload=false);
    QToolButton* addTagButton;
    FlowLayout* tagsLayout;
    QHBoxLayout* paletteLayout;
    RatingControl* ratingControl;
    QLabel *tagScope,*editScope,*paletteFeedback;
    QPushButton* sourceOpen;
    QMap<QString,QFrame*> tagChips;
    struct TagEdit {QJsonArray ids,names;QString mode;};
    QMap<quint64,TagEdit> tagEdits;
    quint64 nextTagEdit=0;
    QStringList displayedTags;
    QString previewKey,paletteKey;
    void renderTags();
    void requestTags(const QString& mode,const QJsonArray& names);
    QMap<QString,QLabel*> info;
    QJsonArray ids() const;
    void addTags();
    void openSource();
public:
    explicit Inspector(Catalog& catalog,QWidget* parent=nullptr);
    void setRows(const Rows& rows);
    void flush();
    void finishTagEdit(quint64 token);
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
signals:
    void tagEditRequested(quint64 token,const QJsonArray& ids,const QString& mode,const QJsonArray& names);
    void editRequested(const QJsonArray& ids,const QString& field,const QJsonValue& value);
    void previewRequested();
    void renameRequested();
    void revealRequested();
    void exportRequested();
};
}
