#pragma once
#include "native.h"
#include <QtCore/QStringList>
namespace Foldera {
namespace I18n {
FOLDERA_API QString text(const char* id);
FOLDERA_API QString plural(const char* id,qint64 count);
FOLDERA_API QString locale();
FOLDERA_API QString resolveLocale(const QString& requested);
FOLDERA_API QStringList supportedLocales();
FOLDERA_API QString languageName(const QString& locale);
}
// Install on the GUI thread before creating windows. An empty request keeps the active language.
FOLDERA_API void initializeUiLanguage(const QString& requested={});
}
