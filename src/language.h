#pragma once

#include <QHash>
#include <QTranslator>

class Language
{
public:
    Language();
    void set(const QString &code);
    QString operator()(const QString &key) const;
    QString code() const { return current; }
private:
    QString current;
    int column = 0;
    QHash<QString, QStringList> rows;
    QTranslator controls;
};
