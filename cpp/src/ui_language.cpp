#include "ui_language.h"
#include <QtCore/QCoreApplication>
#include <QtCore/QTranslator>
#include <QtCore/QLocale>
#include <QtCore/QVariant>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QThread>
#include <atomic>
namespace Foldera {
namespace {
const QStringList codes{"zh-Hans","zh-Hant","en","ja","ko","es","fr","de","ru"};
const QStringList names{QString::fromUtf8("简体中文"),QString::fromUtf8("繁體中文"),"English",QString::fromUtf8("日本語"),QString::fromUtf8("한국어"),QString::fromUtf8("Español"),QString::fromUtf8("Français"),"Deutsch",QString::fromUtf8("Русский")};
QJsonObject readCatalog(const QString& code) {
    QFile file(":/foldera/i18n/"+code+".json");
    if(!file.open(QIODevice::ReadOnly)) qFatal("Cannot read built-in language catalog");
    QJsonParseError error;const auto document=QJsonDocument::fromJson(file.readAll(),&error);
    if(error.error!=QJsonParseError::NoError||!document.isObject()) qFatal("Invalid built-in language catalog");
    return document.object();
}
struct Catalogs {
    QList<QJsonObject> tables;
    std::atomic<int> active{0};
    Catalogs() {for(const auto& code:codes)tables.append(readCatalog(code));}
};
Catalogs& catalogs() {static Catalogs value;return value;}
QTranslator* qtTranslator=nullptr;
bool installed=false;
QString pluralCategory(qint64 count,const QString& code) {
    const quint64 n=count<0?quint64(-(count+1))+1:quint64(count);
    if(code=="zh-Hans"||code=="zh-Hant"||code=="ja"||code=="ko")return "other";
    if(code=="ru") {if(n%10==1&&n%100!=11)return "one";if(n%10>=2&&n%10<=4&&(n%100<12||n%100>14))return "few";return "many";}
    return (code=="fr"?(n==0||n==1):n==1)?"one":"other";
}
QString lookup(const char* id,qint64 count,bool plural) {
    auto& data=catalogs();const auto index=data.active.load(std::memory_order_acquire);
    auto value=data.tables[index].value(QLatin1String(id));
    if(value.isUndefined()) {qCritical("Missing translation ID: %s",id);value=data.tables[0].value(QLatin1String(id));}
    QString result;
    if(value.isObject()) {const auto forms=value.toObject();result=forms.value(pluralCategory(count,codes[index])).toString(forms.value("other").toString());}
    else result=value.toString();
    if(result.isEmpty())result=QString("[%1]").arg(QLatin1String(id));
    if(plural)result.replace("%n",QLocale(codes[index]).toString(count));
    return result;
}
}
namespace I18n {
QString text(const char* id) {return lookup(id,0,false);}
QString plural(const char* id,qint64 count) {return lookup(id,count,true);}
QString locale() {return codes[catalogs().active.load(std::memory_order_acquire)];}
QStringList supportedLocales() {return codes;}
QString resolveLocale(const QString& requested) {
    auto code=requested.trimmed().replace('_','-');
    if(code.isEmpty()||code=="system")code=QLocale::system().bcp47Name();
    if(code.startsWith("zh",Qt::CaseInsensitive))return code.contains("Hant",Qt::CaseInsensitive)||code.endsWith("TW",Qt::CaseInsensitive)||code.endsWith("HK",Qt::CaseInsensitive)||code.endsWith("MO",Qt::CaseInsensitive)?"zh-Hant":"zh-Hans";
    const auto base=code.section('-',0,0).toLower();return codes.contains(base)?base:QString("en");
}
QString languageName(const QString& code) {return names[codes.indexOf(resolveLocale(code))];}
}
void initializeUiLanguage(const QString& requested) {
    auto* app=QCoreApplication::instance();if(!app)return;
    Q_ASSERT(QThread::currentThread()==app->thread());
    if(installed&&requested.isEmpty())return;
    const auto code=requested.isEmpty()?QString("zh-Hans"):I18n::resolveLocale(requested);
    if(installed&&code==I18n::locale())return;
    if(qtTranslator) {app->removeTranslator(qtTranslator);delete qtTranslator;qtTranslator=nullptr;}
    const auto qtCode=code=="zh-Hans"?QString("zh_CN"):code=="zh-Hant"?QString("zh_TW"):code;
    auto* translator=new QTranslator(app);
    if(translator->load(":/foldera/translations/qtbase_"+qtCode+".qm")) {qtTranslator=translator;app->installTranslator(translator);}else {delete translator;if(code!="en")qCritical("Cannot load Qt language catalog");}
    catalogs().active.store(codes.indexOf(code),std::memory_order_release);
    QLocale::setDefault(QLocale(qtCode));installed=true;
}
}
