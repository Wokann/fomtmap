#pragma once
#include <QHash>
#include <QStringList>

class Language;
class Project;

class GameNames {
public:
    void load(const Project &project);
    QString actor(const QString &id) const { return actors.value(id,id); }
    QString item(const QString &id,const Language &ui) const;
    QString season(int index,const Language &ui) const;
    QString layout(QString id,const Language &ui) const;
private:
    QHash<QString,QString> actors,items,places;
    QStringList seasons;
};
