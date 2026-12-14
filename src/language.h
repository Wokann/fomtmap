#pragma once

#include <QHash>
#include <QTranslator>

class Language
{
public:
    explicit Language(const QString &directory = {});
    static QString normalize(QString code);
    QStringList codes() const { return available; }
    QString name(const QString &code) const { return names.value(code,code); }
    void set(const QString &code);
    QString operator()(const QString &key) const;
    QString mapName(const QString &id) const;
    QString code() const { return current; }
private:
    QString current;
    QStringList available;
    QHash<QString,QString> names;
    QHash<QString,QHash<QString,QString>> catalogs;
    QTranslator controls;
};
