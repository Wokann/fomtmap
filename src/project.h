#pragma once
#include "mapsources.h"
#include "scheduleroute.h"

#include <QHash>
#include <QImage>
#include <QMap>
#include <QRect>
#include <QStringList>
#include <QVector>

struct Terrain {
    bool blocked = false;
    bool water = false;
    QString step, interact;
    bool operator==(const Terrain &b) const {
        return blocked==b.blocked && water==b.water && step==b.step && interact==b.interact;
    }
};

struct Layout {
    QString name;
    int width = 0, height = 0;
    QString tiles;
    QStringList palettes, layers;
    QString terrain;
    QVector<Terrain> attributes;
    QVector<int> grid;
    // Other physical grids sharing the dictionary. Region aliases have no cells of their own.
    QMap<QString,QByteArray> otherGrids;
    bool removeAttribute(int index);
    QVector<quint16> cells[3];
    int tileCount = 0;
    bool outdoor=false;
};

struct ScenePatch {
    QString symbol, group, label, condition, source, declaration;
    QString door,placement;
    QString terrainFile;
    QString layerFiles[3];
    QRect area;
    QVector<quint16> layers[3];
    QVector<Terrain> dictionary;
    QVector<int> grid;
    QImage tiles;
    QVector<QRgb> palettes[2];
    int destination=0,firstColor=0,order=0;
    QString key() const { return placement.isEmpty()?symbol:placement+":"+symbol; }
};

class Project {
public:
    QString root, region, localization;
    QStringList regions;
    QStringList localizations;
    QString textDirectory() const { return localization.isEmpty()?region:localization; }
    QStringList names;
    MapSources mapSources;
    QMap<QString,NpcSchedule> schedules;
    struct Fishing { QString map,area,file; QRect bounds; QByteArray original; };
    QMap<int,Fishing> fishing;
    QStringList fishingAreas;
    void editFishing(int id,QString area,QRect bounds);
    Layout map;
    struct Door {
        QString id, file, layout, winterLayout;
        QRect area;
        int layer=0;
        QByteArray original;
        struct State {
            QVector<quint16> tiles;
            Terrain terrain;
            bool preserve=false;
        } states[2], winter[2];
    };
    QMap<QString,Door> doors;
    void moveDoor(const QString &id,QPoint origin);
    void moveScene(const QString &id,QPoint origin);
    void setSceneTerrain(QString placement,QString symbol,QPoint cell,Terrain value);
    QHash<QString,QByteArray> sceneTerrainBytes;
    void flipSceneCell(QString placement,QString symbol,int z,QPoint cell,bool horizontal,bool vertical);
    QHash<QString,QList<ScenePatch>> fixedScenes;
    QHash<QString,QString> placementFiles;
    QHash<QString,QByteArray> sceneBytes;

    void open(const QString &folder, const QString &region, const QString &localization = {});
    void load(const QString &name);
    QImage render(int palette, int visibleMask = 7, const QList<QPair<QPoint,QImage>> &sprites={}) const;
    QImage atlas(int palette, int bank) const;
    QStringList users(const QString &relative) const;
    void save(int layer); // -1 selects the terrain grid.
    QString scriptPath(const QString &symbol) const;
    QString textPath(const QString &symbol) const;
    QStringList scripts() const;
    struct Warp {
        QString map,facing;
        QPoint position;
        bool door=false,horse=false;
    };
    QString eventBody(const Warp &warp) const;
    QString newEvent(const QString &label,const Warp &warp);
    void removeEvent(const QString &symbol);
    void duplicateLayout(const QString &name);
    static constexpr int mapCapacity=0x3c80;
    QStringList extensionGroup() const;
    QString extensionIssue(int width,int height) const;
    bool hasExtensionGit() const;
    void extendLayout(int width,int height,bool blocked=true,bool requireGit=false);
    QSize extensionTarget(bool redo) const;
    void restoreExtension(bool redo);
    void removeLayout();
    void applySeason(int season,int weather,const QImage &flower,const QImage &nightFlower);
    QImage fieldTilemap(const QString &kind,QSize size,int palette) const;
    QHash<QString,QString> fieldScripts;
    QStringList warnings;
    QHash<QString,QStringList> destinations, eventMaps, eventSites;
    QString layoutForMap(QString token,bool winter=false,int level=0) const;
    QString locationForLayout(QString name) const;
    QString seasonalLayout(QString name,bool winter) const;
    void redirectLocation(QString token,QString layout,QString winter,QMap<int,QString> levels);
    QHash<QString,QString> firstTrigger;
    int eventIndex(const Terrain &entry);
    int scriptLine(const QString &symbol) const { return lines.value(symbol,1); }

private:
    struct Definition {
        Layout layout;
        QString attributes, grid, graphicsFile;
    };
    QHash<QString, Definition> definitions;
    QStringList scriptNames;
    QHash<QString, QString> sources, texts;
    QHash<QString, int> lines;
    void indexScripts(const QStringList &terrainSymbols);
    void indexDoors();
    void indexScenes();
    friend struct Scenes;
    friend struct FrameStream;
    QImage sheet;
    QVector<QRgb> colors[2];
    QByteArray originalLayers[3];
    QByteArray originalTerrain;
    QByteArray originalGrid;
    QMap<QString,QByteArray> originalOthers;
    QString gridFile;
    void saveBinaryTerrain();
    int savedAttributes=0;
    qsizetype appendAt=-1;
    bool needsComma=false;
    QVector<QPair<qsizetype, qsizetype>> gridTokens;
    QStringList indexMaps();
    Project currentMaps(const QString &code) const;
    void readTerrain(const Definition &definition);
    void paintTile(QImage &image, int x, int y, quint16 entry, int palette) const;
};
