#pragma once
#include <QRect>
#include <QStringList>
#include <QList>

struct FieldTable {
    struct Row {
        QString slot,kind,map;
        int season;
        QRect area;
        int start,length;
    };
    QString source,header;
    QList<Row> rows;
    bool valid=false;
    static FieldTable read(const QString &root);
    void save(const QString &root,const FieldTable &before) const;
    static QStringList kinds(const QString &map,int season);
    QString change(QString &slot,const QString &map,const QString &kind,int season,QPoint pos,QSize bounds);
private:
    void parse();
    bool macros(int grow=-1);
};
