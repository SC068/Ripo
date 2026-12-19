#include "original_transfer.h"
#include "ui_language.h"
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QCryptographicHash>
#include <filesystem>
#include <chrono>
#include <thread>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
namespace Foldera::Detail {
namespace {
QByteArray checksum(const QString& path) {
    QFile file(path);if(!file.open(QIODevice::ReadOnly))throw Error(file.errorString());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if(!hash.addData(&file))throw Error(file.errorString());return hash.result();
}
bool renameSameVolume(const QString& source,const QString& destination) {
#ifdef Q_OS_WIN
    // Thumbnail readers and antivirus scans can briefly hold a Windows file handle.
    for(int attempt=0;attempt<25;++attempt) {
        if(MoveFileExW(reinterpret_cast<LPCWSTR>(source.utf16()),reinterpret_cast<LPCWSTR>(destination.utf16()),MOVEFILE_WRITE_THROUGH))return true;
        const auto error=GetLastError();if(error==ERROR_NOT_SAME_DEVICE)return false;
        if((error!=ERROR_SHARING_VIOLATION&&error!=ERROR_LOCK_VIOLATION)||attempt==24)break;
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
#else
    std::error_code error;std::filesystem::rename(source.toStdString(),destination.toStdString(),error);
    if(!error)return true;if(error==std::errc::cross_device_link)return false;
#endif
    throw Error(I18n::text("import.move_failed").arg(source));
}
}
OriginalTransfer::OriginalTransfer(const QString& from,const QString& to,bool moving):source(from),destination(to),move(moving) {
    const QFileInfo info(source);size=info.size();mtime=modifiedNs(source);
    if(!info.isFile()||info.isSymLink()||QFileInfo::exists(destination))throw Error(I18n::text("import.move_failed").arg(source));
    if(move&&renameSameVolume(source,destination)){renamed=true;return;}
    if(!QFile::copy(source,destination))throw Error(I18n::text("import.move_failed").arg(source));
    if(move) {
        try {
            digest=checksum(source);
            if(QFileInfo(source).size()!=size||modifiedNs(source)!=mtime||QFileInfo(destination).size()!=size||checksum(destination)!=digest)
                throw Error(I18n::text("import.source_changed").arg(source));
        }catch(...){QFile::remove(destination);throw;}
    }
}
OriginalTransfer::~OriginalTransfer() {if(!kept)rollback();}
bool OriginalTransfer::rollback() {
    if(kept)return true;
    if(renamed) {
        if(QFileInfo::exists(source))return false;
        try {if(!renameSameVolume(destination,source))return false;}catch(...){return false;}
    } else if(QFileInfo::exists(source))QFile::remove(destination);
    kept=true;return true;
}
QString OriginalTransfer::complete() {
    kept=true;
    if(!move||renamed)return {};
    try {
        if(QFileInfo(source).size()!=size||modifiedNs(source)!=mtime||checksum(source)!=digest||!QFile::remove(source))
            return I18n::text("import.original_retained").arg(source);
    }catch(...){return I18n::text("import.original_retained").arg(source);}
    return {};
}
bool restoreImportedOriginal(const QString& stored,const QString& original) {
    if(QFileInfo::exists(original)||!QFileInfo::exists(stored))return false;
    OriginalTransfer transfer(stored,original,true);
    const auto warning=transfer.complete();return warning.isEmpty();
}
}
