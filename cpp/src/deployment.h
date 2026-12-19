#pragma once
#include <QtCore/QCoreApplication>
#include <QtCore/QFileInfo>
#include <QtCore/QDir>
namespace Foldera::Deployment {
inline bool packaged() { return QFileInfo::exists(QCoreApplication::applicationDirPath()+"/ripo-package.json"); }
inline QString root() { return packaged()?QCoreApplication::applicationDirPath():QString::fromUtf8(FOLDERA_PROJECT_ROOT); }
inline QString executable() { return packaged()?QCoreApplication::applicationFilePath():root()+QStringLiteral("/Ripo.exe"); }
}
