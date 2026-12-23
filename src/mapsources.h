#pragma once

#include <QHash>
#include <QMap>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <QStringList>

struct MapSources {
    struct Resource {
        QString source, payload, unit;
        int line;
    };
    QHash<QString, Resource> graphics;
    QHash<QString,QString> paletteSources;
    QString layoutFile, layouts, sceneTiles;
    QString registry;
    QStringList locations;
    QHash<QString,QString> regular,winter,locationPaths,upgrades;
    QHash<QString,QMap<int,QString>> levels;
    QHash<QString,QByteArray> locationBytes;
    bool usesLayout(const QString &token,const QString &name) const {
        return !name.isEmpty() && (regular.value(token)==name || winter.value(token)==name ||
                                   levels.value(token).values().contains(name));
    }
    QStringList layoutNames;
    QHash<QString,QString> layoutPaths;
    QStringList fields(const QString &root,const QString &name) const;
    QStringList terrainIncludes;
    QHash<QString,QString> terrainPaths;
    QHash<QString,QJsonObject> terrainRecords;
    QHash<QString,QMap<QString,QString>> terrainGrids;
    QHash<QString,QMap<QString,QByteArray>> inlineGrids;
    QString gridKey(const QString &file,const QString &region) const;
    static QJsonArray attributeRows(const QJsonObject &record);
    static qsizetype attributeEnd(const QByteArray &data,const QString &file);
    QHash<QString, QString> terrainOwners;
    QStringList tags;
    QSet<QString> defines;

    void scan(const QString &root, const QString &region, const QString &localization);
    QString active(const QByteArray &bytes, const QString &path) const;
    QString authored(const QString &root, const QString &path) const;
};
