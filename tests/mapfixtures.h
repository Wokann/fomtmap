#pragma once

#include "mapsources.h"
#include "project.h"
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

inline QStringList terrainFiles(const MapSources &sources)
{
    auto files=sources.terrainRecords.keys();
    for (const auto &grids:sources.terrainGrids) files.append(grids.values());
    return files;
}

// Exercise the original C parser even when the game only ships binary grids.
inline QByteArray legacyTerrain(const Project &source)
{
    const auto &m=source.map;
    const auto fields=source.mapSources.fields(source.root,m.name);
    QByteArray text="FieldRenderTileAttributes const "+fields[6].toLatin1()+"[] = {\n";
    for (const auto &t:m.attributes)
        text+=QString("    { { %1, %2, %3, %4 } },\n").arg(t.blocked?"true":"false",t.water?"true":"false",
            t.step.isEmpty()?"0":t.step,t.interact.isEmpty()?"0":t.interact).toLatin1();
    text+="};\nu8 const "+fields[7].toLatin1()+"[]["+QByteArray::number(m.width)+"] ALIGN(4) = {\n";
    for (int y=0;y<m.height;++y) {
        QByteArrayList cells;
        for (int x=0;x<m.width;++x) cells<<QByteArray::number(m.grid.at(y*m.width+x));
        text+="    { "+cells.join(", ")+" },\n";
    }
    return text+"};\n";
}
