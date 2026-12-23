#pragma once

#include <QHash>
#include <QSet>
#include <QStringList>

struct MapSources {
    struct Resource {
        QString source, payload, unit;
        int line;
    };
    QHash<QString, Resource> graphics;
    QString layoutFile, layouts, sceneTiles;
    QString registry;
    QStringList layoutNames;
    QHash<QString,QString> layoutPaths;
    QStringList fields(const QString &root,const QString &name) const;
    QStringList terrainIncludes;
    QHash<QString, QString> terrainOwners;
    QStringList tags;
    QSet<QString> defines;

    void scan(const QString &root, const QString &region, const QString &localization);
    QString active(const QByteArray &bytes, const QString &path) const;
    QString authored(const QString &root, const QString &path) const;
};
