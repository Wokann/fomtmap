#pragma once

#include "mapsources.h"
#include <QDir>

inline QStringList graphicsUnits(const QString &root)
{
    QSet<QString> units;
    for (QString region:{"jp","us"}) {
        MapSources sources;
        sources.scan(QDir(root).canonicalPath(),region,{});
        for (const auto &item:sources.graphics) units.insert(item.unit);
    }
    return units.values();
}
