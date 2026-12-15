#include "language.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibraryInfo>
#include <QRegularExpression>

namespace {
QStringList placeholders(const QString &value)
{
    static const QRegularExpression parameter(R"(%L?[1-9][0-9]?)");
    QStringList result;
    for (auto it=parameter.globalMatch(value);it.hasNext();) result.append(it.next().captured());
    result.sort();
    return result;
}
}

QString Language::normalize(QString code)
{
    auto parts=code.toLower().replace('-','_').split('_');
    for (int i=1;i<parts.size();++i)
        if (parts[i].size()==2) parts[i]=parts[i].toUpper();
    return parts.join('_');
}

Language::Language(const QString &directory)
{
    const QDir dir(directory.isEmpty()?QCoreApplication::applicationDirPath()+"/language":directory);
    const QRegularExpression pattern(R"(^.+\.([a-z]{2,8}(?:[-_][a-z0-9]{1,8})*)\.json$)",
                                     QRegularExpression::CaseInsensitiveOption);
    for (const auto &fileName:dir.entryList(QDir::Files,QDir::Name)) {
        const auto match=pattern.match(fileName);
        if (!match.hasMatch()) continue;
        const auto code=normalize(match.captured(1));
        if (catalogs.contains(code)) continue;
        QFile file(dir.filePath(fileName));
        if (!file.open(QIODevice::ReadOnly)) continue;
        const auto doc=QJsonDocument::fromJson(file.readAll());
        if (!doc.isObject()) continue;
        auto obj=doc.object();
        auto label=obj.take("@name").toString().trimmed();
        if (label.isEmpty() || (code!="en" && label=="English")) label=match.captured(1);
        names.insert(code,label);
        auto &messages=catalogs[code];
        for (auto it=obj.constBegin();it!=obj.constEnd();++it) {
            const auto value=it.value().toString();
            if (!value.trimmed().isEmpty() && placeholders(it.key())==placeholders(value))
                messages.insert(it.key(),value);
        }
    }
    // English source strings remain usable even when the whole directory is missing.
    available=names.keys();
    available.removeAll("en");
    available.sort();
    if (!names.contains("en")) names.insert("en","English");
    available.prepend("en");
    if (available.removeAll("zh_CN")) available.prepend("zh_CN");
}

void Language::set(const QString &code)
{
    current=normalize(code);
    if (!names.contains(current)) current="en";
    QCoreApplication::removeTranslator(&controls);
#if QT_VERSION >= QT_VERSION_CHECK(6,0,0)
    const auto translations=QLibraryInfo::path(QLibraryInfo::TranslationsPath);
#else
    const auto translations=QLibraryInfo::location(QLibraryInfo::TranslationsPath);
#endif
    if (current!="en" && (controls.load("qtbase_"+current,":/qtbase") ||
                          controls.load("qtbase_"+current,translations)))
        QCoreApplication::installTranslator(&controls);
}

QString Language::mapName(const QString &id) const
{
    const auto key="map."+id;
    const auto translated=(*this)(key);
    return translated==key?id:translated;
}

QString Language::operator()(const QString &key) const
{
    const auto translated=catalogs.value(current).value(key);
    if (!translated.isEmpty()) return translated;
    return catalogs.value("en").value(key,key);
}
