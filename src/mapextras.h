#pragma once
#include "project.h"

struct MapExtras {
    QString root,file;
    QByteArray bytes;
    QJsonObject doc;
    MapExtras(const Project &p,QString relative);
    void save(QStringList keys,QJsonValue value);
    void relocate(const Layout &map,QVector<QPoint> points);
    void animation(QString symbol,int tile,int duration);
    static QByteArray read(QString root,QString path);
    static void write(QString root,QString path,QByteArray old,QByteArray next);
};

struct FrameStream {
    QVector<QByteArray> frames;
    int tiles=0;
    FrameStream(const Project &p,QString symbol);
    QImage preview(Project p,int start,int frame,int palette) const;
};

struct MiniMap {
    struct Layer {
        QString symbol,file;
        QRect rect;
        QByteArray bytes;
        int plane;
        int cell(QPoint tile) const;
    };
    QVector<Layer> layers;
    QImage tiles;
    QVector<QRgb> colors;
    QString root;
    QSize size;
    MiniMap(const Project &p,bool farm,int season,QMap<QString,int> options={});
    QImage render() const;
    void set(int layer,QPoint tile,int value);
};
