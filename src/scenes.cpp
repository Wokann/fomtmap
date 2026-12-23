#include "scenes.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QtEndian>
#include <stdexcept>

namespace {
using Regex = QRegularExpression;
QByteArray contents(const QString &root,const QString &file)
{
    const auto path=QFileInfo(root+'/'+file).canonicalFilePath();
    if (!path.startsWith(root+'/')) return {};
    QFile f(path);
    return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();
}

int lineAt(const QString &text,qsizetype position)
{
    return int(QStringView(text).left(position).count('\n'))+1;
}

// Conditions are deliberately restricted to audited call sites. The engine reads
// placements and all image/terrain bytes from the open project, never from a ROM.
struct Rule
{
    QString group, label, condition;
};

Rule rule(const QString &token)
{
    static const Regex building(R"(^g(FarmHouse|Barn|Coop)Level(\d+)(Winter)?Patch$)");
    auto match=building.match(token);
    if (match.hasMatch()) {
        const auto kind=match.captured(1);
        const auto key=kind=="FarmHouse"?"farm_house":kind=="Barn"?"barn":"coop";
        return {kind,"Level "+match.captured(2),QString("farm.%1.GetUpgradeLevel() == %2")
                .arg(key,match.captured(2))};
    }
    static const QHash<QString,Rule> rules{
        {"SUPERMARKET_RUCKSACK_DISPLAY",{"Rucksack","On display",
            "level == 0 || (level == 1 && GetDaysSinceFirstRucksackUpgrade() == 7)"}},
        {"SUPERMARKET_BLUE_FEATHER_DISPLAY",{"Blue feather","On display",
            "ShouldDisplaySupermarketBlueFeather()"}},
        {"SUPERMARKET_SPRING_DISPLAY",{"Season","Spring","season == SEASON_SPRING"}},
        {"SUPERMARKET_SUMMER_DISPLAY",{"Season","Summer","season == SEASON_SUMMER"}},
        {"SUPERMARKET_FALL_DISPLAY",{"Season","Fall","season == SEASON_FALL"}},
        {"INN_2F_VAN_COUNTER",{"Van","Shop counter",
            "van_introduction_event_state == 2 && weekday == DAY_OF_WEEK_WEDNESDAY"}},
        {"MINERAL_BEACH_FRISBEE_COUNTER",{"Beach day","Frisbee counter",
            "beach_day_festival_active == FESTIVAL_PHASE_INITIAL"}},
        {"MINERAL_BEACH_PARASOLS",{"Parasols","Summer","season == SEASON_SUMMER"}},
        {"BEACH_COTTAGE_EXTERIOR",{"Beach cottage","Built","HasSeasideCottage()"}},
        {"BEACH_COTTAGE_EXTERIOR_WINTER",{"Beach cottage","Built","HasSeasideCottage()"}},
        {"TOWN_COTTAGE_EXTERIOR",{"Town cottage","Built","HasTownCottage()"}},
        {"TOWN_COTTAGE_EXTERIOR_WINTER",{"Town cottage","Built","HasTownCottage()"}}
    };
    if (token.startsWith('g') && token.endsWith("Patch")) {
        if (token=="gInn2FVanCounterPatch") return rules.value("INN_2F_VAN_COUNTER");
        auto key=token.mid(1,token.size()-6);
        key.replace(Regex("([a-z])([A-Z0-9])"),"\\1_\\2");
        return rules.value(key.toUpper());
    }
    return rules.value(token);
}

void require(bool value)
{
    if (!value) throw std::runtime_error("Unresolved scene resource");
}

QVector<int> integers(const QString &text,int limit)
{
    QVector<int> result;
    static const Regex split(R"([\s,{}]+)");
    for (const auto &s : text.split(split,Qt::SkipEmptyParts)) {
        bool ok=false;
        int n=s.toInt(&ok,0);
        require(ok && n>=0 && n<limit);
        result.append(n);
    }
    return result;
}

struct Resources
{
    QString root, graphics, terrain;
    const MapSources *sources=nullptr;
    void tiles(ScenePatch &patch,int z,const QString &symbol) const
    {
        if (symbol=="nullptr") return;
        const int count=patch.area.width()*patch.area.height();
        Regex pattern(R"(\bu16\s+(?:const\s+)?)"+symbol+
            R"re(\s*\[\]\s*(?:ALIGN\(4\)\s*)?=\s*(?:INCBIN_U16\("([^"]+)"\)|\{([^;]*)\})\s*;)re");
        const auto m=pattern.match(graphics);
        require(m.hasMatch());
        auto &out=patch.layers[z];
        if (!m.captured(1).isEmpty()) {
            auto raw=contents(root,sources->authored(root,m.captured(1)));
            require(raw.size()==count*2);
            out.resize(count);
            qFromLittleEndian<quint16>(raw.constData(),count,out.data());
        } else {
            const auto values=integers(m.captured(2),65536);
            require(values.size()==count);
            for (int v:values) out.append(quint16(v));
        }
    }
    void attributes(ScenePatch &patch,const QString &dict,const QString &grid) const
    {
        if (dict=="nullptr" && grid=="nullptr") return;
        const auto table=Regex(R"(\b)"+dict+R"(\[\]\s*=\s*\{([^;]+)\};)").match(terrain);
        const auto indices=Regex(R"(\b)"+grid+R"(\[\]\[(\d+)\]\s*(?:ALIGN\(4\)\s*)?=\s*\{([^;]+)\};)").match(terrain);
        require(table.hasMatch() && indices.hasMatch() && indices.captured(1).toInt()==patch.area.width());
        static const Regex attr(R"(\{\s*\{\s*(true|false)\s*,\s*(true|false)\s*,\s*(\w+)\s*,\s*(\w+)\s*\}\s*\})");
        auto script=[](QString v){return v=="0" || v=="0x0000"?QString():v;};
        auto body=table.captured(1);
        for (auto it=attr.globalMatch(body);it.hasNext();) {
            const auto m=it.next();
            patch.dictionary.append({m.captured(1)=="true",m.captured(2)=="true",script(m.captured(3)),script(m.captured(4))});
        }
        require(!patch.dictionary.isEmpty() && patch.dictionary.size()==body.count("{{")+body.count("{ {"));
        patch.grid=integers(indices.captured(2),int(patch.dictionary.size()));
        // Some winter variants intentionally use one fewer row of the same grid.
        const int count=patch.area.width()*patch.area.height();
        require(patch.grid.size()>=count);
        patch.grid.resize(count);
    }
};
}

Scenes Scenes::read(const Project &base)
{
    Scenes result;
    auto text=[&](const QString &file){return QString::fromUtf8(contents(base.root,file));};
    const QString worldPath="src/world_saved_map.cc";
    const auto world=text(worldPath);
    const auto descriptors=text("src/field_render_rect_descriptors.cc");
    // A resource stored with the base house may only be loaded after an upgrade.
    QHash<QString,QString> ids,refreshLayouts,conditions;
    static const Regex enumerator(R"(\b(DOOR_\w+)\s*=\s*(\d+)\b)");
    const auto header=text("include/constants/doors.h");
    for (auto it=enumerator.globalMatch(header);it.hasNext();) {
        const auto m=it.next();
        ids.insert(m.captured(2),m.captured(1));
    }
    static const Regex refresh(R"((?:if\s*\(([^\n]+)\)\s*)?RefreshWorldDoorPatch\(\s*this\s*,\s*(\w+)\s*\))");
    const QString prefix="case MAP_DATA_";
    for (auto it=refresh.globalMatch(world);it.hasNext();) {
        const auto m=it.next();
        const auto id=ids.value(m.captured(2),m.captured(2));
        const auto start=world.lastIndexOf(prefix,m.capturedStart());
        if (start<0) continue;
        const auto name=world.mid(start+prefix.size(),world.indexOf(':',start)-start-prefix.size()).trimmed().toLower();
        if (!base.names.contains(name)) continue;
        refreshLayouts.insert(id,name);
        conditions.insert(id,m.captured(1));
    }
    auto condition=[&](const QString &id,int i) {
        auto result=id+" = "+QString::number(i);
        if (!conditions.value(id).isEmpty()) result+=" · "+conditions.value(id);
        return result;
    };
    for (const auto &door:base.doors) {
        const bool winter=door.winterLayout==base.map.name;
        if (door.layout!=base.map.name && !winter) continue;
        for (int i=0;i<2;++i) {
            const auto &state=winter?door.winter[i]:door.states[i];
            ScenePatch p;
            p.door=door.id;
            p.group=door.id.mid(5).replace('_',' ');
            p.label=i?"Open":"Closed";
            p.symbol=door.id+":"+p.label;
            p.condition=condition(door.id,i);
            p.source=p.declaration=door.file;
            p.area=door.area;
            p.layers[door.layer]=state.tiles;
            if (!state.preserve) {
                p.dictionary.append(state.terrain);
                p.grid.fill(0,state.tiles.size());
            }
            result.patches.append(p);
        }
    }
    const auto doorData=text("src/map_patch_flags.cc");
    const QString scope=base.map.name.toUpper();
    Resources resources;
    QHash<QString,QString> declarations;
    const Regex includePatch(R"re(#include\s+"(data/maps/[\w./-]+\.inc)")re");
    const Regex identifier(R"(/\*\s*FIELD_RENDER_PATCH_(\w+)\s*\*/)");
    const Regex namedPatch(R"(\b(g\w+Patch)\s*=\s*\{)");
    for (auto it=includePatch.globalMatch(descriptors);it.hasNext();) {
        const auto path=it.next().captured(1);
        const auto fragment=text(path);
        for (auto id=namedPatch.globalMatch(fragment);id.hasNext();)
            declarations[id.next().captured(1)]=path;
        for (auto id=identifier.globalMatch(fragment);id.hasNext();)
            declarations[id.next().captured(1)]=path;
    }
    auto prepare=[&]{
        if (!resources.graphics.isEmpty()) return;
        resources.root=base.root;
        resources.sources=&base.mapSources;
        resources.graphics=base.mapSources.sceneTiles;
        resources.terrain=text("src/field_render_resource_data.cc");
        QSet<QString> owners;
        for (const auto &path:base.mapSources.terrainIncludes) {
            const auto owner=base.mapSources.terrainOwners.value(path);
            if (!owners.contains(owner)) {
                resources.terrain+='\n'+text(owner);
                owners.insert(owner);
            }
            if (!path.endsWith("/terrain.inc")) resources.terrain+='\n'+text(path);
        }
    };
    auto add=[&](QString token,Rule state,const QString &path,int line,int x,int y) {
        if (state.group.isEmpty()) return;
        const bool named=token.startsWith("g");
        for (const auto &p:result.patches)
            if (p.symbol==token && p.area.topLeft()==QPoint(x,y)) return;
        const auto file=declarations.value(token,named?QString("src/field_render_rect_descriptors.cc"):QString());
        const auto data=file=="src/field_render_rect_descriptors.cc"?descriptors:text(file);
        const auto prefix=named?R"(\b)"+token+R"(\s*=\s*)":
            R"(/\*\s*FIELD_RENDER_PATCH_)"+token+R"(\s*\*/\s*)";
        Regex pattern(prefix + R"(\{\s*(\w+)\s*,\s*(\w+)\s*,\s*\{\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*\}\s*,\s*(\w+)\s*,\s*(\w+)(?:\[0\])?\s*,?\s*\})");
        auto m=pattern.match(data);
        ScenePatch p;
        p.symbol=token;
        p.group=state.group;
        p.label=state.label;
        p.condition=state.condition;
        p.source=path+":"+QString::number(line);
        p.declaration=file+":"+QString::number(lineAt(data,qMax<qsizetype>(0,m.capturedStart())));
        p.area=QRect(x,y,m.captured(1).toInt(nullptr,0),m.captured(2).toInt(nullptr,0));
        try {
            require(m.hasMatch() && !p.area.isEmpty() && QRect(0,0,base.map.width,base.map.height).contains(p.area));
            prepare();
            for (int z=0;z<3;++z) resources.tiles(p,z,m.captured(3+z));
            resources.attributes(p,m.captured(6),m.captured(7));
            result.patches.append(p);
        } catch (const std::runtime_error &) {
            result.unavailable.append(token);
        }
    };
    static const Regex calls(R"(ApplyMapTilePatch\(\s*this\s*,\s*(?:gFieldRenderRectDescriptors\[FIELD_RENDER_PATCH_(\w+)\]|(g\w+Patch))\s*,\s*(\d+)\s*,\s*(\d+)\s*\))");
    for (auto it=calls.globalMatch(world);it.hasNext();) {
        const auto m=it.next();
        const auto token=m.captured(1)+m.captured(2);
        const auto state=rule(token);
        if (state.group.isEmpty()) continue;
        const auto caseStart=world.lastIndexOf("case MAP_",m.capturedStart());
        if (caseStart<0) continue;
        const auto before=world.mid(caseStart,world.indexOf(':',caseStart)-caseStart);
        if (before!="case MAP_DATA_"+scope && before!="case MAP_"+scope) continue;
        add(token,state,worldPath,lineAt(world,m.capturedStart()),m.captured(3).toInt(),m.captured(4).toInt());
    }
    // Legacy door records point to descriptors owned by each layout directory.
    static const Regex pair(R"(/\*\s*(DOOR_\w+)\s*\*/\s*\{\s*&(g\w+)\s*,\s*&(g\w+)\s*,\s*(\w+)\s*,\s*(\w+))");
    for (auto it=pair.globalMatch(doorData);it.hasNext();) {
        const auto m=it.next();
        const auto id=m.captured(1);
        const auto owner=refreshLayouts.value(id,declarations.value(m.captured(2)).section('/',2,2));
        const bool winter=owner+"_winter"==base.map.name;
        if (base.doors.contains(id) || (owner!=base.map.name && !winter)) continue;
        for (int i=0;i<2;++i) {
            auto token=m.captured(2+i);
            if (winter) {
                token.replace(i?"DoorOpenPatch":"DoorClosedPatch",i?"DoorWinterOpenPatch":"DoorWinterClosedPatch");
                if (!declarations.contains(token) || !doorData.contains("&"+token)) continue;
            }
            const auto before=result.patches.size();
            add(token,{id.mid(5).replace('_',' '),i?"Open":"Closed",condition(id,i)},
                "src/map_patch_flags.cc",lineAt(doorData,m.capturedStart()),m.captured(4).toInt(nullptr,0),
                m.captured(5).toInt(nullptr,0));
            if (result.patches.size()>before) result.patches.last().door=id;
        }
    }
    if (scope=="CHURCH" && !pair.match(doorData).hasMatch()) {
        static const Regex namedDoor(R"(&(gChurch(Back|Confessional)DoorClosedPatch)\s*,\s*&(gChurch\2DoorOpenPatch)\s*,\s*(\w+),\s*(\w+))");
        static const Regex door(R"(FIELD_RENDER_PATCH_(CHURCH_(\w+)_DOOR_CLOSED)\],\s*&gFieldRenderRectDescriptors\[FIELD_RENDER_PATCH_(\w+_OPEN)\],\s*(\w+),\s*(\w+))");
        for (const auto *pattern:{&door,&namedDoor}) for (auto it=pattern->globalMatch(doorData);it.hasNext();) {
            const auto m=it.next();
            for (int open : {0,1}) {
                const auto name=m.captured(2).toUpper()=="BACK"?"Back door":"Confessional";
                const QString state=open?"Open":"Closed";
                add(m.captured(open?3:1),{name,state,"DOOR_CHURCH_"+m.captured(2).toUpper()+" = "+QString::number(open)},
                    "src/map_patch_flags.cc",lineAt(doorData,m.capturedStart()),
                    m.captured(4).toInt(nullptr,0),m.captured(5).toInt(nullptr,0));
            }
        }
    }
    return result;
}

Layout Scenes::compose(const Layout &base,const QList<int> &selection) const
{
    Layout result=base;
    for (int i=0;i<patches.size();++i) {
        if (!selection.contains(i)) continue;
        const auto &p=patches.at(i);
        const int first=int(result.attributes.size());
        result.attributes+=p.dictionary;
        for (int y=0;y<p.area.height();++y)
            for (int x=0;x<p.area.width();++x) {
                const int dst=(p.area.y()+y)*result.width+p.area.x()+x;
                const int src=y*p.area.width()+x;
                for (int z=0;z<3;++z)
                    if (!p.layers[z].isEmpty()) result.cells[z][dst]=p.layers[z].at(src);
                if (!p.grid.isEmpty() && !result.grid.isEmpty()) result.grid[dst]=first+p.grid.at(src);
            }
    }
    return result;
}
