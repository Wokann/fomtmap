#include "scenes.h"

#include <QFile>
#include <QDir>
#include <QJsonDocument>
#include <algorithm>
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
            const auto file=sources->authored(root,m.captured(1));
            require((file.startsWith("data/maps/") || file.startsWith("graphics/")) && file.endsWith(".map") &&
                    QFileInfo(root+'/'+file).canonicalFilePath()==root+'/'+file);
            patch.layerFiles[z]=file;
            auto raw=contents(root,file);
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

static void sceneCheck(bool ok,const QString &site)
{
    if (!ok) throw std::runtime_error(("Invalid scene: "+site).toStdString());
}

static QString sceneSymbol(QJsonValue value,QString file,bool nullable=false)
{
    if (nullable && value.isNull()) return "nullptr";
    static const Regex valid(R"(^[A-Za-z_]\w*\z)");
    auto name=value.toString();
    sceneCheck(valid.match(name).hasMatch() && name!="nullptr",file+": "+name);
    return name;
}

static QPoint coordinates(QJsonValue value,QString site,int min)
{
    auto a=value.toArray();
    int x=a.at(0).toInt(-1),y=a.at(1).toInt(-1);
    sceneCheck(a.size()==2 && x>=min && y>=min && x<=255 && y<=255,site);
    return {x,y};
}

static void visual(const Project &p,ScenePatch &patch,const QJsonObject &obj)
{
    if (!obj.contains("tiles")) return;
    const auto site=patch.declaration+" "+patch.symbol;
    auto tile=sceneSymbol(obj.value("tiles"),site);
    const auto payload=p.mapSources.graphics.value(tile).payload;
    sceneCheck(payload.startsWith("graphics/") && payload.endsWith(".4bpp.lz"),site+": "+tile);
    const auto path=p.mapSources.authored(p.root,payload.chopped(8)+".bmp");
    patch.tiles=QImage::fromData(contents(p.root,path),"BMP");
    patch.destination=obj.value("destinationTile").toInt(-1);
    sceneCheck(patch.tiles.format()==QImage::Format_Indexed8 && patch.tiles.width()%8==0 && patch.tiles.height()%8==0 &&
               patch.destination>=0 && patch.destination<=1023 &&
               patch.tiles.width()/8*(patch.tiles.height()/8)<=1024-patch.destination,site+": "+path);
    const auto palettes=obj.value("palettes").toArray();
    const int first=obj.value("firstPaletteBank").toInt(),count=obj.value("paletteBankCount").toInt();
    sceneCheck(palettes.size()==2 && first>=1 && first<=15 && count>0 && count<=16-first,site+": palette range");
    patch.firstColor=(first-1)*16;
    for (int i=0;i<2;++i) {
        if (i && palettes.at(i).isNull()) continue;
        const auto symbol=sceneSymbol(palettes.at(i),site);
        const auto palette=p.mapSources.paletteSources.value(symbol);
        sceneCheck(!palette.isEmpty(),site+": "+symbol);
        const auto data=contents(p.root,p.mapSources.authored(p.root,palette)).simplified().split(' ');
        sceneCheck(data.size()>=3+48*count && data[0]=="JASC-PAL" && data[2].toInt()*3==data.size()-3,site+": "+symbol);
        for (int n=3;n<3+48*count;n+=3) {
            int rgb[3];
            for (int c=0;c<3;++c) {
                bool ok=false;
                rgb[c]=data[n+c].toInt(&ok);
                sceneCheck(ok && rgb[c]>=0 && rgb[c]<=255,site+": "+symbol);
            }
            patch.palettes[i]<<qRgb(rgb[0],rgb[1],rgb[2]);
        }
    }
}

void Project::indexScenes()
{
    QDir maps(root+"/data/maps");
    for (const auto &owner:maps.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
        const QString rel="data/maps/"+owner+"/scenes/";
        const QDir dir(root+'/'+rel);
        if (!dir.exists()) continue;
        sceneCheck(dir.canonicalPath()==dir.absolutePath(),rel);
        for (const auto &file:dir.entryList({"*.json"},QDir::Files)) {
            const auto path=rel+file;
            sceneCheck(QFileInfo(root+'/'+path).canonicalFilePath()==root+'/'+path,path);
            sceneBytes.insert(path,contents(root,path));
        }
    }
    if (sceneBytes.isEmpty()) return;
    QHash<QString,QString> terrainFiles;
    for (const auto &path:mapSources.terrainOwners.keys()) {
        if (!path.endsWith(".terrain.json")) continue;
        sceneCheck(QFileInfo(root+'/'+path).canonicalFilePath()==root+'/'+path,path);
        const auto raw=contents(root,path);
        const auto obj=QJsonDocument::fromJson(raw).object();
        sceneCheck(obj["attributes"].isObject() && obj["grid"].isArray(),path);
        MapSources::attributeEnd(raw,path);
        for (const auto &key:{"attributesSymbol","gridSymbol"}) {
            const auto symbol=sceneSymbol(obj[key],path);
            sceneCheck(!terrainFiles.contains(symbol),path+" duplicate "+symbol);
            terrainFiles.insert(symbol,path);
        }
        sceneTerrainBytes.insert(path,raw);
    }
    Resources resources;
    resources.root=root;
    resources.sources=&mapSources;
    resources.graphics=mapSources.sceneTiles;
    resources.terrain=QString::fromUtf8(contents(root,"src/field_render_resource_data.cc"));
    for (const auto &path:mapSources.terrainIncludes)
        if (!path.endsWith("/terrain.inc")) resources.terrain+='\n'+mapSources.active(contents(root,path),path);
    const auto world=QString::fromUtf8(contents(root,"src/world_saved_map.cc"));
    QHash<QString,ScenePatch> symbols;
    auto files=sceneBytes.keys();
    files.sort();
    for (const auto &file:files) {
        const auto data=sceneBytes.value(file);
        const auto doc=QJsonDocument::fromJson(data).object();
        sceneCheck(doc.value("patches").isArray() && doc.value("placements").isArray(),file);
        for (const auto &entry:doc.value("patches").toArray()) {
            auto obj=entry.toObject();
            ScenePatch p;
            p.symbol=sceneSymbol(obj.value("symbol"),file);
            const auto site=file+": "+p.symbol;
            sceneCheck(!symbols.contains(p.symbol),site+" duplicate");
            p.declaration=file+":"+QString::number(1+data.left(data.indexOf('"'+p.symbol.toUtf8()+'"')).count('\n'));
            const auto size=coordinates(obj.value("sizeTiles"),site,1);
            p.area=QRect(0,0,size.x(),size.y());
            const auto layers=obj.value("layers").toArray();
            sceneCheck(layers.size()==3,site);
            for (int i=0;i<3;++i) {
                const auto layer=sceneSymbol(layers.at(i),site,true);
                try { resources.tiles(p,i,layer); }
                catch (const std::runtime_error &) { sceneCheck(false,site+": "+layer); }
            }
            auto dict=sceneSymbol(obj.value("terrainAttributes"),site,true);
            auto grid=sceneSymbol(obj.value("terrainGrid"),site,true);
            if (terrainFiles.contains(dict) || terrainFiles.contains(grid)) {
                p.terrainFile=terrainFiles.value(grid);
                const auto path=p.terrainFile;
                const auto obj=QJsonDocument::fromJson(sceneTerrainBytes.value(path)).object();
                sceneCheck(obj["attributesSymbol"]==dict && obj["gridSymbol"]==grid,site+" "+dict+" / "+grid);
                for (const auto &entry:MapSources::attributeRows(obj)) {
                    const auto a=entry.toObject();
                    sceneCheck(a["blocksMovement"].isBool() && a["water"].isBool(),path);
                    for (auto key:{"step","interact"})
                        sceneCheck(a[key].isNull() || sources.contains(a[key].toString()),path+" "+key+" "+a[key].toString());
                    p.dictionary.append(Terrain{a["blocksMovement"].toBool(),a["water"].toBool(),
                                                a["step"].toString(),a["interact"].toString()});
                }
                sceneCheck(!p.dictionary.isEmpty() && p.dictionary.size()<=256,path);
                const auto rows=obj["grid"].toArray();
                sceneCheck(rows.size()>=size.y(),site+" "+path);
                for (const auto &row:rows) {
                    const auto cells=row.toArray();
                    sceneCheck(cells.size()==size.x(),site+" "+path);
                    for (const auto &cell:cells) {
                        const int n=cell.toInt(-1);
                        sceneCheck(n>=0 && n<p.dictionary.size(),path+" grid");
                        if (p.grid.size()<size.x()*size.y()) p.grid.append(n);
                    }
                }
            } else {
                try { resources.attributes(p,dict,grid); }
                catch (const std::runtime_error &) { sceneCheck(false,site+": "+dict+" / "+grid); }
            }
            visual(*this,p,obj);
            symbols.insert(p.symbol,p);
        }
    }
    for (const auto &file:files) {
        const auto data=sceneBytes.value(file);
        for (const auto &entry:QJsonDocument::fromJson(data).object().value("placements").toArray()) {
            const auto row=entry.toObject();
            const auto id=sceneSymbol(row.value("id"),file);
            const auto site=file+": "+id;
            const auto name=sceneSymbol(row.value("layout"),site);
            const auto layout=name.mid(9).toLower();
            const auto items=row.value("patches").toArray();
            sceneCheck(!items.isEmpty() && !placementFiles.contains(id) && name=="MAP_DATA_"+layout.toUpper() &&
                       definitions.contains(layout),site+": "+name);
            placementFiles.insert(id,file);
            const auto pos=coordinates(row.value("originTiles"),site,0);
            const auto &base=definitions.constFind(layout)->layout;
            const auto line=world.indexOf(Regex("\\bPLACEMENT_"+id+"\\b"));
            QSet<QString> seen;
            for (const auto &value:items) {
                const auto token=sceneSymbol(value,site);
                sceneCheck(symbols.contains(token) && !seen.contains(token),site+": "+token);
                seen.insert(token);
                auto patch=symbols.value(token);
                patch.area.moveTopLeft(pos);
                sceneCheck(QRect(0,0,base.width,base.height).contains(patch.area),site+": bounds");
                for (int i=0;i<3;++i)
                    sceneCheck(patch.layers[i].isEmpty() || !base.layers[i].isEmpty(),site+": layer "+QString::number(i));
                patch.placement=id;
                patch.order=line<0?world.size():line;
                patch.source=file+":"+QString::number(1+data.left(data.indexOf('"'+id.toUtf8()+'"')).count('\n'));
                const auto known=rule(token);
                patch.group=known.group.isEmpty()?id:known.group;
                patch.label=known.label.isEmpty()?token:known.label;
                patch.condition=known.condition.isEmpty()?id:known.condition;
                if (line>=0) patch.condition+="\nsrc/world_saved_map.cc:"+QString::number(lineAt(world,line));
                fixedScenes[layout]<<patch;
            }
        }
    }
    for (auto &list:fixedScenes)
        std::stable_sort(list.begin(),list.end(),[](const ScenePatch &a,const ScenePatch &b){return a.order<b.order;});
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
    result.patches.append(base.fixedScenes.value(base.map.name));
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

void Scenes::apply(Project &preview,const QList<int> &selection) const
{
    bool rice=false;
    for (int i:selection) if (patches.at(i).symbol=="gRoseSquareRiceCakeFestivalVisual") rice=true;
    auto ordered=*this;
    auto active=selection;
    if (rice) {
        for (int i=0;i<patches.size();++i) {
            if (patches.at(i).symbol!="gRoseSquareCookingFestivalVisual") continue;
            ordered.patches.append(patches.at(i));
            active.removeAll(i);
            active.append(ordered.patches.size()-1);
            break;
        }
    }
    preview.map=ordered.compose(preview.map,active);
    for (int i=0;i<ordered.patches.size();++i) {
        const auto &patch=ordered.patches.at(i);
        if (!active.contains(i) || patch.tiles.isNull()) continue;
        const int columns=preview.sheet.width()/8;
        const int sourceColumns=patch.tiles.width()/8;
        const int count=sourceColumns*(patch.tiles.height()/8);
        const int needed=patch.destination+count;
        if (needed>preview.map.tileCount) {
            QImage expanded(preview.sheet.width(),8*((needed+columns-1)/columns),QImage::Format_Indexed8);
            expanded.fill(0);
            for (int y=0;y<preview.sheet.height();++y)
                memcpy(expanded.scanLine(y),preview.sheet.constScanLine(y),preview.sheet.width());
            preview.sheet=expanded;
            preview.map.tileCount=needed;
        }
        for (int t=0;t<count;++t) {
            const int dst=patch.destination+t;
            for (int y=0;y<8;++y)
                memcpy(preview.sheet.scanLine(dst/columns*8+y)+dst%columns*8,
                       patch.tiles.constScanLine(t/sourceColumns*8+y)+t%sourceColumns*8,8);
        }
        const bool timed=patch.symbol!="gRoseSquareCookingFestivalVisual" || rice;
        for (int bank=0;bank<2;++bank) {
            const auto &palette=patch.palettes[bank && timed && !patch.palettes[1].isEmpty()?1:0];
            for (int k=0;k<palette.size();++k) preview.colors[bank][patch.firstColor+k]=palette[k];
        }
    }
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
