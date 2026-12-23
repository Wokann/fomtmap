#include "project.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QtEndian>
#include <stdexcept>

namespace {
void check(bool valid,const QString &detail)
{
    if (!valid) throw std::runtime_error(detail.toStdString());
}

QByteArray readAsset(const QString &path)
{
    QFile f(path);
    check(QFileInfo(path).canonicalFilePath()==path && f.open(QIODevice::ReadOnly),path);
    const auto data=f.readAll();
    check(!data.isEmpty() && f.error()==QFile::NoError,path);
    return data;
}

QPoint pairOf(const QJsonObject &obj,const QString &key)
{
    const auto values=obj.value(key).toArray();
    check(values.size()==2 && values.at(0).toInt(-1)>=0 && values.at(1).toInt(-1)>=0 &&
          values.at(0).toInt()<=255 && values.at(1).toInt()<=255,key);
    return {values.at(0).toInt(),values.at(1).toInt()};
}
}

void Project::indexDoors()
{
    static const QRegularExpression identifier("^DOOR_[A-Za-z0-9_]+$");
    static const QRegularExpression filename("^[-A-Za-z0-9_.]+\\.map$");
    const QDir maps(root+"/data/maps");
    check(maps.canonicalPath()==maps.absolutePath(),maps.path());
    for (const auto &owner:maps.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
        const auto relative="data/maps/"+owner+"/doors/";
        const QDir dir(root+'/'+relative);
        if (!dir.exists()) continue;
        check(dir.canonicalPath()==dir.absolutePath(),relative);
        for (const auto &file:dir.entryList({"*.json"},QDir::Files,QDir::Name)) {
            Door d;
            d.file=relative+file;
            d.original=readAsset(root+'/'+d.file);
            const auto obj=QJsonDocument::fromJson(d.original).object();
            d.id=obj.value("door").toString();
            check(identifier.match(d.id).hasMatch() && !doors.contains(d.id),d.file+": door "+d.id);
            // The resource directory can be shared by several upgrade levels.
            const auto layoutId=obj.value("layout").toString();
            const auto name=layoutId.mid(9).toLower();
            check(layoutId=="MAP_DATA_"+name.toUpper() && definitions.contains(name),d.file+": layout");
            const auto &layout=definitions.constFind(name)->layout;
            d.layout=name;
            const auto pos=pairOf(obj,"originTiles"), size=pairOf(obj,"sizeTiles");
            check(size.x()>0 && size.y()>0 && pos.x()<=layout.width-size.x() &&
                  pos.y()<=layout.height-size.y(),d.file+": bounds");
            d.area=QRect(pos,QSize(size.x(),size.y()));
            d.layer=obj.value("layer").toInt(-1);
            check(d.layer>=0 && d.layer<3 && !layout.layers.at(d.layer).isEmpty() &&
                  !layout.terrain.isEmpty(),d.file+": layer or terrain");
            auto readState=[&](const QJsonObject &variant,int i,Door::State &out,bool winter){
                const auto state=variant.value(i?"open":"closed").toObject();
                const auto path=state.value("tilemap").toString();
                check(filename.match(path).hasMatch(),d.file+": tilemap");
                const auto raw=readAsset(dir.filePath(path));
                const auto count=size.x()*size.y();
                check(raw.size()==count*2,d.file+": "+path);
                out.tiles.resize(count);
                qFromLittleEndian<quint16>(raw.constData(),count,out.tiles.data());
                const auto terrain=state.value("terrain").toString();
                out.preserve=terrain=="preserve";
                check((out.preserve || (!winter && terrain==(i?"clear":"blocked"))) &&
                      state.contains("interact")==(!i && !out.preserve),d.file+": terrain or interaction");
                out.terrain.blocked=terrain=="blocked";
                if (state.contains("interact")) {
                    const auto script=state.value("interact").toString();
                    check(script.startsWith("EventScript_") && sources.contains(script),d.file+": interact "+script);
                    out.terrain.interact=script;
                    if (!eventMaps[script].contains(name)) eventMaps[script]<<name;
                    if (!firstTrigger.contains(script)) firstTrigger.insert(script,name);
                    eventSites[script]<<d.file+":"+QString::number(1+d.original.left(d.original.indexOf(script.toUtf8())).count('\n'));
                }
            };
            for (int i=0;i<2;++i) readState(obj,i,d.states[i],false);
            if (obj.contains("winter")) {
                const auto winter=obj.value("winter").toObject();
                const auto token=winter.value("layout").toString();
                const auto target=token.mid(9).toLower();
                check(token=="MAP_DATA_"+target.toUpper() && target!=name && definitions.contains(target),
                      d.file+": winter layout");
                const auto &other=definitions.constFind(target)->layout;
                check(QRect(0,0,other.width,other.height).contains(d.area) && !other.layers.at(d.layer).isEmpty(),
                      d.file+": winter bounds or layer");
                d.winterLayout=target;
                for (int i=0;i<2;++i) readState(winter,i,d.winter[i],true);
            }
            doors.insert(d.id,d);
        }
    }
}
