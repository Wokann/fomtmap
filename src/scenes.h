#pragma once

#include "project.h"
#include <QRect>

struct ScenePatch
{
    QString symbol, group, label, condition, source, declaration;
    QString door;
    QRect area;
    QVector<quint16> layers[3];
    QVector<Terrain> dictionary;
    QVector<int> grid;
};

struct Scenes
{
    QList<ScenePatch> patches;
    QStringList unavailable;
    static Scenes read(const Project &base);
    Layout compose(const Layout &base,const QList<int> &selection) const;
};
