#pragma once

#include <QHash>
#include <QImage>
#include <QStringList>
#include <QVector>

struct Terrain {
    bool blocked = false;
    bool water = false;
    QString step, interact;
};

struct Layout {
    QString name;
    int width = 0, height = 0;
    QString tiles;
    QStringList palettes, layers;
    QString terrain;
    QVector<Terrain> attributes;
    QVector<int> grid;
    QVector<quint16> cells[3];
    int tileCount = 0;
};

class Project {
public:
    QString root, region;
    QStringList names;
    Layout map;

    void open(const QString &folder, const QString &region);
    void load(const QString &name);
    QImage render(int palette, int visibleMask = 7) const;
    QImage atlas(int palette, int bank) const;
    QStringList users(const QString &relative) const;
    void save(int layer); // -1 selects the terrain grid.
    QString scriptPath(const QString &symbol) const;
    QString textPath(const QString &symbol) const;
    QStringList scripts() const;
    QStringList warnings;
    int scriptLine(const QString &symbol) const { return lines.value(symbol,1); }

private:
    struct Definition {
        Layout layout;
        QString attributes, grid;
    };
    QHash<QString, Definition> definitions;
    QStringList scriptNames;
    QHash<QString, QString> sources, texts;
    QHash<QString, int> lines;
    void indexScripts(const QStringList &terrainSymbols);
    QImage sheet;
    QVector<QRgb> colors[2];
    QByteArray originalLayers[3];
    QByteArray originalTerrain;
    QVector<QPair<qsizetype, qsizetype>> gridTokens;
    void index();
    void readTerrain(const Definition &definition);
    void paintTile(QImage &image, int x, int y, quint16 entry, int palette) const;
};
