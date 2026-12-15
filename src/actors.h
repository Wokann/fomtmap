#pragma once

#include <QHash>
#include <QImage>

struct FieldIcons {
    QHash<QString,QImage> images[2];
    void load(const QString &root);
};

struct Actors {
    QHash<QString,QString> scripts;
    QHash<QString,QList<QImage>> frames;
    QHash<QString,QVector<QList<QImage>>> walking;
    void load(const QString &root);
};
