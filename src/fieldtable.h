#pragma once
#include <QRect>
#include <QStringList>
#include <QList>
#include <QMap>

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
    QString error;
    bool fixedSlots() const { return !documents.isEmpty(); }
    QString site(const QString &slot) const;
    int changes(const FieldTable &before) const;
    static FieldTable read(const QString &root);
    void save(const QString &root,const FieldTable &before) const;
    static QStringList kinds(const QString &map,int season);
    QString change(QString &slot,const QString &map,const QString &kind,int season,QPoint pos,QSize bounds);
private:
    QMap<QString,QString> documents,bindings,paths;
    QMap<QString,QSize> limits;
    void parseLocations(const QString &root);
    bool replaceItem(const Row &target,const QString &kind,QRect rect);
    void parse();
    bool macros(int grow=-1);
};
