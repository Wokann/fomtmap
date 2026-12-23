#pragma once

#include <QMap>
#include <QMetaType>
#include <QPolygon>
#include <QStringList>

class ScheduleRoute {
    friend struct NpcSchedule;
public:
    bool json() const { return !scheduleFile.isEmpty(); }
    bool current() const;
    bool load(const QString &fileName,int index,const QByteArray &digest,const QPolygon &expected);
    static ScheduleRoute forPreview(QPoint origin,bool speed,const QString &points);
    QPolygon path() const;
    void move(int node,QPoint position);
    QByteArray revised() const;
    QString preview(int minute,int node,int &highlight) const;
    bool save();
    bool changed() const { return revised()!=original; }
    bool insert(int after,QPoint target);
    bool remove(int node);
    bool canResize() const { return json() || headerOffset>=0; }
    bool canRemove(int node) const { return canResize() && node>0 && node<=steps.size() && (json() || !initialCount || steps.size()>1); }
    bool resized() const { return steps.size()!=initialCount; }
    QString headerName() const;
    QByteArray revisedHeader() const;
    QString detail(int node) const;
    bool speed=false;
    int parameter(int node) const { return steps.at(node-1).parameter; }
    void setParameter(int node,int value);
    int waitFrames(int node) const { return node && speed?steps.at(node-1).wait:0; }
    int waitFacing(int node) const { return node && speed?steps.at(node-1).facing:0; }
    void setWait(int node,int frames,int facing);
    int travelFrames(int node,int distance) const;
    qint64 duration() const;
    struct Frame { int node=0, facing=0, left=0; bool waiting=false; QPointF position; };
    Frame frameAt(qint64 current) const;
    bool controls(int node,bool vertical) const;
    QStringList references;
private:
    QString scheduleFile;
    QByteArray scheduleBytes;
    QByteArray revisedJson() const;
    QString jsonPreview(int node,int &highlight) const;
    bool saveJson() const;
    struct Step { int coord,parameter,wait,facing; bool vertical; };
    QVector<Step> steps;
    QMap<int,QStringList> entrySources;
    int payloadIndex=0;
    bool numericFlags=false;
    QPoint start;
    QString file,header;
    QByteArray original,declaration,pointName,objectName;
    int initialCount=0,headerOffset=-1,headerLength=0;
    int coordOffset=0,coordLength=0;
    int rowBegin=0,rowEnd=0,pointsBegin=0,pointsEnd=0;
    QByteArray payloadLine() const;
    QByteArray pointLine(const Step &step) const;
};
Q_DECLARE_METATYPE(ScheduleRoute)

struct NpcSchedule {
    struct Entry { int minute,path; QString region; };
    struct Path { QString map; int facing; ScheduleRoute route; };
    QStringList choices;
    QVector<QVector<Entry>> tables;
    QVector<Path> paths;
    QString symbol,selector;
    bool merged=false;
    enum Action { Bind, AddTable, DeleteTable, AddEntry, DeleteEntry, AddPath, DeletePath };
    void modify(Action action,int table,int entry,int path,int minute=0,QString map={},
                QPoint start={},bool speed=false,int facing=0) const;
    QStringList locations() const { return maps.keys(); }
    static QMap<QString,NpcSchedule> read(const QString &root,const QString &region,const QStringList &regions);
    void change(int table,int entry,int minute,int path) const;
private:
    QString folder,region;
    QStringList regions;
    QMap<QString,int> maps;
    QByteArray schedules,geometry;
    void parse();
};
