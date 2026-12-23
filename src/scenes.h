#pragma once

#include "project.h"
#include <QRect>

struct Scenes
{
    QList<ScenePatch> patches;
    QStringList unavailable;
    static Scenes read(const Project &base);
    Layout compose(const Layout &base,const QList<int> &selection) const;
    void apply(Project &preview,const QList<int> &selection) const;
};
