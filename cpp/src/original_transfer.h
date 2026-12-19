#pragma once
#include "library.h"
namespace Foldera::Detail {
class OriginalTransfer {
    QString source,destination;
    QByteArray digest;
    qint64 size=0,mtime=0;
    bool move=false,renamed=false,kept=false;
public:
    OriginalTransfer(const QString& source,const QString& destination,bool move);
    ~OriginalTransfer();
    bool usedRename() const {return renamed;}
    void keep() {kept=true;}
    QString complete();
    bool rollback();
};
bool restoreImportedOriginal(const QString& stored,const QString& original);
}
