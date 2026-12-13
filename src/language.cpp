#include "language.h"

#include <QCoreApplication>
#include <QFile>
#include <QLibraryInfo>

Language::Language()
{
    QFile file(":/i18n/messages.tsv");
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Missing language catalog");
    for (const auto &line : QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts)) {
        auto fields = line.trimmed().split('\t');
        if (fields.size() != 4 || rows.contains(fields.first()))
            qFatal("Invalid language catalog row: %s", qPrintable(line));
        rows.insert(fields.first(), fields);
    }
}

void Language::set(const QString &code)
{
    const QStringList locales = {"en", "zh_CN", "ja", "de"};
    column = qMax(0, int(locales.indexOf(code)));
    current = locales.at(column);
    QCoreApplication::removeTranslator(&controls);
    if (column && controls.load("qtbase_" + current, QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        QCoreApplication::installTranslator(&controls);
}

QString Language::operator()(const QString &key) const
{
    return rows.value(key).value(column, key);
}
