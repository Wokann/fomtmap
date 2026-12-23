#include "project.h"
#include "fieldtable.h"
#include "scriptformat.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QFile>
#include <QPainter>
#include <QFileInfo>
#include "regexanchor.h"
#include <QSaveFile>
#include <QSet>
#include <QtEndian>
#include <stdexcept>

namespace {
[[noreturn]] void fail(const QString &message)
{
    throw std::runtime_error(message.toUtf8().constData());
}

QString resolve(const QString &root, const QString &relative)
{
    const auto canonical = QFileInfo(root + '/' + relative).canonicalFilePath();
    if (canonical.isEmpty() || !canonical.startsWith(root + '/'))
        fail("Missing or external project file: " + relative);
    return canonical;
}

QByteArray read(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        fail(path + ": " + file.errorString());
    const auto data = file.readAll();
    if (file.error() != QFile::NoError)
        fail(path + ": " + file.errorString());
    return data;
}

int number(const QString &text)
{
    bool ok;
    const int n = text.toInt(&ok, 0);
    if (!ok)
        fail("Unexpected integer: " + text);
    return n;
}

QString asset(const QString &payload)
{
    QString path = payload;
    if (path.endsWith(".lz"))
        path.chop(3);
    if (path.endsWith(".4bpp"))
        return path.chopped(5) + ".bmp";
    if (path.endsWith(".gbapal"))
        return path.chopped(7) + ".pal";
    if (path.endsWith(".map"))
        return path;
    fail("Unexpected map asset: " + payload);
}

QVector<QRgb> readPalette(const QString &path)
{
    auto values = read(path).simplified().split(' ');
    if (values.size() < 3 || values[0] != "JASC-PAL" || values[1] != "0100"
        || values[2].toInt() != 240 || values.size() != 3 + 240 * 3)
        fail("Expected 15 banks of 16 colors: " + path);
    QVector<QRgb> colors;
    for (int i = 3; i < values.size(); i += 3) {
        int channel[3];
        for (int j = 0; j < 3; ++j) {
            bool ok;
            channel[j] = values[i + j].toInt(&ok);
            if (!ok || channel[j] < 0 || channel[j] > 255)
                fail("Invalid RGB value: " + path);
        }
        colors.append(qRgb(channel[0], channel[1], channel[2]));
    }
    return colors;
}

// Strip comments without removing line breaks or offsets. Keep strings for includes.
QString uncomment(QString data)
{
    static const QRegularExpression comments(R"re("(?:\\.|[^"\\])*"|//[^\n]*|/\*[\s\S]*?\*/)re");
    const auto raw = data;
    for (auto i = comments.globalMatch(raw); i.hasNext();) {
        const auto m = i.next();
        if (m.captured().startsWith('"')) continue;
        for (auto j=m.capturedStart(); j<m.capturedEnd(); ++j)
            if (data.at(j)!='\n') data[j]=' ';
    }
    return data;
}
} // namespace

void Project::open(const QString &folder, const QString &gameRegion,const QString &localization)
{
    Project next;
    next.root = QDir(folder).canonicalPath();
    next.region = gameRegion.toLower();
    if (next.root.isEmpty() || !QStringList{"jp", "us", "eu", "de"}.contains(next.region))
        fail("Invalid project directory or region");
    // config.mk selects text/<LOCALIZATION>/script independently of LANGUAGE_CODE.
    // Discover packs from their marker without executing project Makefiles.
    const QDir text(next.root+"/text");
    const QStringList base={"jp","us","eu","de"};
    next.regions=base;
    if (QFileInfo::exists(next.root+"/Makefile")) {
        const auto make=QString::fromUtf8(read(resolve(next.root,"Makefile")));
        const auto declared=QRegularExpression(R"((?m)^[ \t]*(?:REGIONS|REGION_TARGETS)[ \t]*:?=[ \t]*([a-zA-Z \t]+)[ \t]*\r?$)").match(make);
        if (declared.hasMatch()) {
            QStringList supported;
            for (const auto &code:declared.captured(1).simplified().toLower().split(' '))
                if (base.contains(code) && !supported.contains(code)) supported<<code;
            if (!supported.isEmpty()) next.regions=supported;
        }
    }
    if (!next.regions.contains(next.region)) next.region=next.regions.first();
    next.localizations=next.regions;
    for (const auto &name:text.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks,QDir::Name)) {
        if (base.contains(name,Qt::CaseInsensitive) || name.contains(QRegularExpression("\\s"))) continue;
        const auto dir=text.filePath(name);
        if (QFileInfo(dir+"/localization.mk").isFile() && QFileInfo(dir+"/script").isDir()
            && QFileInfo(dir+"/script").canonicalFilePath()==dir+"/script")
            next.localizations.append(name);
    }
    next.localization=base.contains(localization.toLower())?localization.toLower():localization;
    if (!next.localization.isEmpty() && !next.localizations.contains(next.localization))
        fail("Unknown LOCALIZATION: "+localization);
    next.indexScripts(next.indexMaps());
    const auto items=FieldTable::read(next.root);
    if (!items.error.isEmpty()) fail(items.error);
    next.schedules=NpcSchedule::read(next.root,next.region,next.regions);
    *this = std::move(next);
}

Project Project::currentMaps(const QString &code) const
{
    Project disk;
    disk.root=root;
    disk.region=code;
    disk.localization=localization;
    disk.indexMaps();
    return disk;
}

QStringList Project::indexMaps()
{
    auto source = [&](const QString &path) {
        return mapSources.active(read(resolve(root,path)),path);
    };
    mapSources.scan(root,region,localization);
    QHash<QString, QString> terrainFiles;
    const QRegularExpression references(R"re(\{\s*\{\s*(?:true|false)\s*,\s*(?:true|false)\s*,\s*(\w+)\s*,\s*(\w+))re");
    QSet<QString> terrainSymbols;
    QMultiHash<QString,QString> triggers;
    for (auto it=mapSources.terrainRecords.cbegin();it!=mapSources.terrainRecords.cend();++it) {
        const auto grid=it.value().value("grid");
        if (grid.isObject()) for (const auto &code:regions)
            if (!grid.toObject().contains(code)) fail(it.key()+": missing grid for "+code);
        const auto attrs=MapSources::attributeRows(it.value());
        if (attrs.isEmpty() || attrs.size()>256) fail(it.key()+": invalid terrain table");
        for (const auto &value:attrs) {
            const auto attr=value.toObject();
            if (!attr.value("blocksMovement").isBool() || !attr.value("water").isBool()) fail(it.key()+": invalid flags");
            for (QString key:{"step","interact"}) {
                if (attr.value(key).isNull()) continue;
                const auto token=attr.value(key).toString();
                static const QRegularExpression event(R"(^EventScript_[A-Za-z0-9_]+\z)");
                if (!event.match(token).hasMatch()) fail(it.key()+": invalid "+key+" "+token);
                triggers.insert(it.key(),token);
                terrainSymbols.insert(token);
            }
        }
    }
    const QRegularExpression grid(R"(\bu8\s+const\s+(\w+)\[)");
    for (const auto &path : mapSources.terrainIncludes) {
        const auto body = source(path);
        for (auto ref = references.globalMatch(body); ref.hasNext();) {
            auto match = ref.next();
            for (int i : {1,2}) {
                const auto token=match.captured(i);
                triggers.insert(path,token);
                if (token.front().isLetter() && token!="EventScript_None") terrainSymbols.insert(token);
            }
        }
        for (auto gridIt = grid.globalMatch(body); gridIt.hasNext();) {
            const auto key = gridIt.next().captured(1);
            if (terrainFiles.contains(key))
                fail("Ambiguous terrain grid: " + key);
            terrainFiles.insert(key, path);
        }
    }

    for (const auto &name:mapSources.layoutNames) {
        const auto data=mapSources.fields(root,name);
        if (definitions.contains(name))
            fail("Unexpected layout: " + name);
        auto &def = definitions[name];
        auto &item = def.layout;
        item.name = name;
        auto lookup = [&](const QString &key) -> QString {
            if (key == "nullptr")
                return {};
            const auto it = mapSources.graphics.constFind(key);
            if (it == mapSources.graphics.cend())
                fail("Unresolved map resource: " + key + " in " + name);
            const auto path = asset(it->payload);
            const bool layer=path.startsWith("data/maps/") && path.endsWith(".map");
            if ((!path.startsWith("graphics/") && !layer) || QDir::cleanPath(path)!=path || path.contains('\\'))
                fail("Invalid graphics path: "+path);
            return mapSources.authored(root,path);
        };
        item.tiles = lookup(data[0]);
        for (int i = 1; i < 3; ++i)
            item.palettes.append(lookup(data[i]));
        for (int i = 3; i < 6; ++i)
        {
            item.layers.append(lookup(data[i]));
            if (def.graphicsFile.isEmpty() && !item.layers.last().isEmpty())
                def.graphicsFile=mapSources.graphics.value(data[i]).unit;
        }
        def.attributes = data[6];
        def.grid = data[7];
        item.terrain = mapSources.terrainPaths.value(name,terrainFiles.value(def.grid));
        if (item.terrain.isEmpty() && (def.grid != "nullptr" || def.attributes != "nullptr"))
            fail("Unresolved terrain: " + name);
        item.outdoor=data[10]=="MAP_ENVIRONMENT_OUTDOOR_RULES";
        item.width = number(data[8]);
        item.height = number(data[9]);
        if (item.width <= 0 || item.height <= 0 || qint64(item.width) * item.height > 1024 * 1024)
            fail("Invalid layout dimensions: " + name);
        names << name;
    }
    if (names.isEmpty())
        fail("No active map layouts found");
    for (const auto &name:names)
        for (const auto &symbol:triggers.values(definitions.value(name).layout.terrain))
            if (!firstTrigger.contains(symbol)) firstTrigger.insert(symbol,name);
    return terrainSymbols.values();
}

QString Project::locationForLayout(QString name) const
{
    QString base=name;
    base.remove(QRegularExpression("(_winter|_upgrade_[0-9]+)$"));
    const auto inferred="MAP_"+base.toUpper();
    QStringList matches;
    for (const auto &token:mapSources.locations)
        if (mapSources.usesLayout(token,name))
            matches<<token;
    if (matches.contains(inferred)) return inferred;
    if (!matches.isEmpty()) return matches.first();
    return mapSources.regular.contains(inferred)?QString():inferred;
}

QString Project::seasonalLayout(QString name,bool winter) const
{
    const auto token=locationForLayout(name);
    if (mapSources.regular.contains(token)) return mapSources.winter.contains(token)?layoutForMap(token,winter):name;
    if (!mapSources.locationBytes.isEmpty()) return name;
    auto base=name;
    if (base.endsWith("_winter")) base.chop(7);
    const auto target=winter?base+"_winter":base;
    return names.contains(target)?target:name;
}

QString Project::layoutForMap(QString token,bool winter,int level) const
{
    if (winter && mapSources.winter.contains(token)) return mapSources.winter.value(token);
    if (mapSources.regular.contains(token)) return mapSources.levels.value(token).value(level,mapSources.regular.value(token));
    token.remove(QRegularExpression("^MAP_(?:DATA_)?"));
    token=token.toLower();
    if (names.contains(token)) return token;
    static const QRegularExpression mine(R"(^(spring|lake)_mine_floor_(\d+)$)");
    const auto floor=mine.match(token);
    if (floor.hasMatch()) {
        int n=floor.captured(2).toInt();
        if (n>255) return {};
        if (!n) token="mine_starting_floor";
        else if (n==9 && floor.captured(1)=="lake") token="lake_mine_underground_lake";
        else if (n%5==0) token="mine_floor_multiple_of_five";
        else if (n%3==0) token="mine_floor_multiple_of_three";
        else token="mine_standard_floor";
    } else if (token.startsWith("mothers_hill_summit_")) token="mothers_hill_summit";
    return names.contains(token)?token:QString();
}

void Project::indexScripts(const QStringList &terrainSymbols)
{
    const QDir scriptsDir(resolve(root,"data/scripts"));
    const QRegularExpression def(R"(\bvoid\s+([a-zA-Z_]\w*)\s*\(\s*(?:void)?\s*\)\s*\{)");
    const ScriptFormat format(root);
    const QRegularExpression inc(R"re(#include\s+"([\w./-]+\.h)")re");
    const QRegularExpression call("\\b"+format.jump+R"(\s*\(\s*([a-zA-Z_]\w*)\s*\))");
    const QRegularExpression literal(R"re("(?:\\.|[^"\\])*")re");
    QSet<QString> called;
    QHash<QString,QStringList> related;
    auto add=[&](const QString &script,const QString &map){
        if (!map.isEmpty() && names.contains(map) && !eventMaps[script].contains(map)) eventMaps[script]<<map;
    };
    for (const auto &file : scriptsDir.entryList({"*"+format.source},QDir::Files,QDir::Name)) {
        const auto relative = "data/scripts/"+file;
        auto body = uncomment(QString::fromUtf8(read(resolve(root,relative))));
        QStringList headers;
        for (auto it=inc.globalMatch(body);it.hasNext();) {
            const auto h=it.next().captured(1);
            if (format.headers().contains(h) || h.startsWith("constants/"))
                continue;
            headers.append(h);
        }
        body.replace(literal,QString());
        for (auto it=def.globalMatch(body);it.hasNext();) {
            const auto match=it.next();
            const auto symbol=match.captured(1);
            if (sources.contains(symbol)) fail("Ambiguous script: "+symbol);
            sources[symbol]=relative;
            const auto nextFunction=def.match(body,match.capturedEnd());
            const auto function=body.mid(match.capturedEnd(),nextFunction.hasMatch()?
                nextFunction.capturedStart()-match.capturedEnd():-1);
            static const QRegularExpression mapToken(R"(\bMAP_[A-Z0-9_]+\b)");
            for (auto m=mapToken.globalMatch(function);m.hasNext();) {
                const auto token=m.next().captured();
                add(symbol,layoutForMap(token));
                if (mapSources.winter.contains(token)) add(symbol,mapSources.winter.value(token));
                for (const auto &level:mapSources.levels.value(token)) add(symbol,level);
            }
            for (auto c=call.globalMatch(function);c.hasNext();) {
                const auto other=c.next().captured(1);
                related[symbol]<<other;
                related[other]<<symbol;
            }
            static const QRegularExpression change(R"(\bChangeMap\s*\(\s*(MAP_\w+))");
            for (auto jump=change.globalMatch(function);jump.hasNext();) {
                const auto target=layoutForMap(jump.next().captured(1));
                if (names.contains(target) && !destinations[symbol].contains(target))
                    destinations[symbol].append(target);
            }
            lines[symbol]=int(QStringView(body).left(match.capturedStart()).count('\n'))+1;
            if (!symbol.endsWith("_FomtmapUnused")) scriptNames.append(symbol);
            auto header=symbol+format.header;
            if (!headers.contains(header) && headers.size()==1) header=headers.first();
            if (headers.contains(header)) {
                const auto path="text/"+textDirectory()+"/script/"+header;
                const QFileInfo info(root+'/'+path);
                if (info.isFile() && info.canonicalFilePath()==root+'/'+path) texts[symbol]=path;
                else warnings<<"Missing regional header: "+path;
            }
        }
        for (auto it=call.globalMatch(body);it.hasNext();) called.insert(it.next().captured(1));
    }
    scriptNames.sort();
    indexDoors();
    indexScenes();
    for (const auto &name:names) {
        for (const auto &patch:fixedScenes.value(name)) {
            for (const auto &attr:patch.dictionary) for (const auto &symbol:{attr.step,attr.interact}) {
                if (symbol.isEmpty() || !sources.contains(symbol)) continue;
                add(symbol,name);
                if (!eventSites[symbol].contains(patch.source)) eventSites[symbol]<<patch.source;
            }
        }
    }
    QSet<QString> overlayEvents;
    for (const auto &name:names) {
        const auto path=mapSources.terrainPaths.value(name);
        if (path.isEmpty()) continue;
        const auto data=read(resolve(root,path));
        static const QRegularExpression event(R"re("(?:step|interact)"\s*:\s*"(EventScript_\w+)")re");
        const auto text=QString::fromLatin1(data);
        for (auto it=event.globalMatch(text);it.hasNext();) {
            const auto m=it.next();
            const auto token=m.captured(1);
            const auto site=path+":"+QString::number(1+text.left(m.capturedStart()).count('\n'));
            if (!eventSites[token].contains(site)) eventSites[token]<<site;
            add(token,name);
        }
    }
    for (const auto &door:doors)
        for (const auto &state:door.states) overlayEvents.insert(state.terrain.interact);
    for (const auto &path:mapSources.terrainIncludes) {
        const auto name=path.section('/',2,2);
        if (!names.contains(name) || path==definitions.value(name).layout.terrain) continue;
        const auto body=mapSources.active(read(resolve(root,path)),path);
        static const QRegularExpression event(R"(\bEventScript_\w+\b)");
        for (auto it=event.globalMatch(body);it.hasNext();) {
            const auto m=it.next();
            if (!sources.contains(m.captured())) continue;
            overlayEvents.insert(m.captured());
            add(m.captured(),name);
            eventSites[m.captured()]<<path+":"+QString::number(1+body.left(m.capturedStart()).count('\n'));
        }
    }
    // An overlay's interaction belongs to its source layout. Keep ordinary
    // transition scripts ordered by their existing destination references.
    for (const auto &symbol:scriptNames) {
        const auto trigger=firstTrigger.value(symbol);
        if (!overlayEvents.contains(symbol) || trigger.isEmpty()) {
            add(symbol,trigger);
            continue;
        }
        eventMaps[symbol].removeAll(trigger);
        eventMaps[symbol].prepend(trigger);
    }

    // Native code also binds scripts to map patches, mine cells and fishing areas.
    const QDir src(root+"/src");
    QMultiHash<QString,QString> areas;
    if (QFileInfo::exists(root+"/include/fishing_area.hh")) {
        const auto header=QString::fromUtf8(read(resolve(root,"include/fishing_area.hh")));
        const QRegularExpression token(R"((?m)^\s*(FISHING_AREA_\w+)\s*[,=])");
        for (auto it=token.globalMatch(header);it.hasNext();) {
            const auto name=it.next().captured(1);
            if (name!="FISHING_AREA_COUNT" && name!="FISHING_AREA_NONE") fishingAreas<<name;
        }
    }
    for (auto it=mapSources.locationPaths.cbegin();it!=mapSources.locationPaths.cend();++it) {
        const auto path=QFileInfo(it.value()).path()+"/fishing.json";
        if (!QFileInfo::exists(root+'/'+path)) continue;
        const auto raw=read(resolve(root,path));
        const auto doc=QJsonDocument::fromJson(raw);
        const auto entries=doc.object();
        if (!doc.isObject() || QString::fromUtf8(raw).count(QRegularExpression(R"re("\d+"\s*:)re"))!=entries.size())
            fail(path+" duplicate or invalid keys");
        for (const auto &key:entries.keys()) {
            const int id=key.toInt();
            const auto row=entries[key].toObject();
            const auto a=row["boundsTiles"].toArray();
            const auto area=row["area"].toString();
            if (id<0 || key!=QString::number(id) || fishing.contains(id) || !fishingAreas.contains(area) ||
                a.size()!=4) fail(path+" invalid fishing area "+key);
            const int x=a.at(0).toInt(-1),y=a.at(1).toInt(-1),r=a.at(2).toInt(-1),b=a.at(3).toInt(-1);
            if (x<0 || y<0 || r<x || b<y || r>65535 || b>65535) fail(path+" invalid bounds "+key);
            for (auto name:{mapSources.regular.value(it.key()),mapSources.winter.value(it.key())}) {
                if (name.isEmpty()) continue;
                const auto &m=definitions.constFind(name)->layout;
                if (r>=m.width || b>=m.height) fail(path+" outside "+name);
            }
            fishing.insert(id,{it.key(),area,path,QRect(QPoint(x,y),QPoint(r,b)),raw});
            areas.insert(area,layoutForMap(it.key()));
        }
    }
    if (fishing.isEmpty() && src.exists("fishing_area.cc")) {
        auto body=uncomment(QString::fromUtf8(read(resolve(root,"src/fishing_area.cc"))));
        const QRegularExpression area(R"(\{\s*(MAP_\w+),[^{}]+?\b(FISHING_AREA_\w+)\s*\})");
        for (auto i=area.globalMatch(body);i.hasNext();) {
            auto a=i.next();
            areas.insert(a.captured(2),layoutForMap(a.captured(1)));
        }
    }
    const QRegularExpression native(R"(\bEventScript_\w+\b)");
    const QRegularExpression patch(R"(\bFieldRenderTileAttributes\s+const\s+(\w+)TerrainAttributes\s*\[\]\s*=\s*\{([^;]*)\};)");
    const QList<QPair<QString,QString>> patchMaps={
        {"gMapChurch","church"},{"gCoopLevel","farm"},{"gFarmHouseLevel","farm"},{"gBarnLevel","farm"},
        {"gMapFarmhouse","farmhouse"},{"gFarmhouse","farmhouse"},{"gMapSupermarket","supermarket"},
        {"gMapClinic","mineral_clinic_2f"},{"gMapInnBack","inn_1f"},{"gMapInnAnn","inn_back_room"},
        {"gMapInnDoug","inn_back_room"},{"gMapInn2F","inn_2f"},{"gMapAjaWinery","aja_winery_2f"},
        {"gMapSaibara","blacksmith"}};
    const QRegularExpression branch(R"(\bcase\s+(\w+)\s*:\s*((?:(?!\b(?:case|default|break|return)\b)[\s\S])*))");
    for (const auto &file:src.entryList({"*.cc","*.c"},QDir::Files)) {
        const auto relative="src/"+file;
        const auto raw=read(resolve(root,relative));
        if (!raw.contains("EventScript_")) continue;
        auto body=uncomment(QString::fromUtf8(raw)).replace(literal,QString());
        if (file=="world_saved_map.cc") {
            // Fixed field objects install their own interaction ID at runtime.
            const QRegularExpression fixed(R"(case\s+FIELD_ITEM_(\w+)\s*:\s*fixed_tiles\s*=\s*true;((?:(?!case\s+FIELD_ITEM_)[\s\S])*?)interaction\s*=\s*(EventScript_\w+)\s*;)");
            const QRegularExpression layout(R"(case\s+MAP_DATA_(\w+)\s*:)");
            for (auto i=fixed.globalMatch(body);i.hasNext();) {
                const auto m=i.next();
                const auto block=m.captured(2);
                if (block.contains("case FIELD_ITEM_")) continue;
                fieldScripts[m.captured(1)]=m.captured(3);
                for (auto j=layout.globalMatch(block);j.hasNext();) add(m.captured(3),j.next().captured(1).toLower());
            }
        }
        int line=1,previous=0;
        for (auto i=native.globalMatch(body);i.hasNext();) {
            auto m=i.next();
            if (!sources.contains(m.captured())) continue;
            line+=QStringView(body).mid(previous,m.capturedStart()-previous).count('\n');
            previous=m.capturedStart();
            eventSites[m.captured()]<<relative+":"+QString::number(line);
        }
        for (auto i=patch.globalMatch(body);i.hasNext();) {
            auto p=i.next();
            for (const auto &binding:patchMaps) if (p.captured(1).startsWith(binding.first))
                for (auto j=native.globalMatch(p.captured(2));j.hasNext();) add(j.next().captured(),binding.second);
        }
        for (auto i=branch.globalMatch(body);i.hasNext();) {
            auto b=i.next();
            auto key=b.captured(1);
            auto locations=areas.values(key);
            if (key.startsWith("MAP_")) locations<<layoutForMap(key);
            if (key=="MINE_CELL_DOWN_LADDER" || key=="MINE_CELL_UP_LADDER")
                locations<<"mine_starting_floor"<<"mine_standard_floor"<<"mine_floor_multiple_of_three"
                         <<"mine_floor_multiple_of_five"<<"lake_mine_underground_lake";
            if (locations.isEmpty()) continue;
            for (auto j=native.globalMatch(b.captured(2));j.hasNext();) {
                auto symbol=j.next().captured();
                for (const auto &map:locations) add(symbol,map);
            }
        }
    }
    const auto direct=eventMaps;
    for (const auto &symbol:scriptNames) if (direct.value(symbol).isEmpty()) {
        QSet<QString> candidates;
        for (const auto &other:related.value(symbol))
            for (const auto &map:direct.value(other)) candidates.insert(map);
        if (candidates.size()==1) add(symbol,*candidates.cbegin());
        else if (!candidates.isEmpty()) {
            // Several concrete layouts can still identify one logical destination.
            QStringList matches;
            for (const auto &token:mapSources.locations) {
                bool covers=true;
                for (const auto &name:candidates)
                    if (!mapSources.usesLayout(token,name)) { covers=false; break; }
                if (covers) matches<<token;
            }
            if (matches.size()==1) add(symbol,layoutForMap(matches.first()));
        }
    }
    const auto tablePath=format.table;
    if (QFileInfo::exists(root+'/'+QString(tablePath))) {
        const auto body=uncomment(QString::fromUtf8(read(resolve(root,tablePath))));
        const QRegularExpression entry(R"((?:^|,|\n)\s*([a-zA-Z_]\w*)\s*(?=,|\s*\}))");
        QSet<QString> registered;
        for (auto it=entry.globalMatch(body);it.hasNext();) {
            const auto symbol=it.next().captured(1);
            if (symbol=="NULL") continue;
            if (!sources.contains(symbol)) warnings<<"Table entry without definition: "+symbol;
            if (registered.contains(symbol)) warnings<<"Repeated table entry: "+symbol;
            registered.insert(symbol);
        }
        for (const auto &symbol : scriptNames)
            if (!registered.contains(symbol)) warnings<<"Definition absent from table: "+symbol;
    } else warnings<<"Missing script table";
    for (const auto &symbol : terrainSymbols) {
        // mapcompiler emits <door>_INTERACT from the validated closed state.
        const QString suffix="_INTERACT";
        if (symbol.endsWith(suffix) && doors.contains(symbol.chopped(suffix.size()))) continue;
        if (!sources.contains(symbol)) warnings<<"Missing terrain script: "+symbol;
    }
    for (const auto &symbol : called)
        if (!sources.contains(symbol)) warnings<<"Missing "+format.jump+" target: "+symbol;
    warnings.removeDuplicates();
    warnings.sort();
}

QStringList Project::scripts() const
{
    return scriptNames;
}

QString Project::scriptPath(const QString &symbol) const
{
    return sources.contains(symbol) ? resolve(root,sources.value(symbol)) : QString();
}

QString Project::textPath(const QString &symbol) const
{
    return texts.contains(symbol) ? resolve(root,texts.value(symbol)) : QString();
}

QStringList Project::users(const QString &relative) const
{
    QStringList results;
    if (relative.isEmpty())
        return results;
    for (const auto &name : names) {
        const auto &item = definitions.constFind(name)->layout;
        if (item.terrain == relative || mapSources.terrainGrids.value(item.terrain).values().contains(relative)
            || item.tiles == relative || item.layers.contains(relative)
            || item.palettes.contains(relative))
            results << name;
    }
    return results;
}

void Project::load(const QString &name)
{
    const auto it = definitions.constFind(name);
    if (it == definitions.cend()) fail("Unknown layout: " + name);
    Project next = *this;
    auto &out = next.map;
    out = it->layout;
    next.sheet = QImage(resolve(root, out.tiles), "BMP");
    if (next.sheet.format() != QImage::Format_Indexed8 || next.sheet.width() % 8
        || next.sheet.height() % 8 || qint64(next.sheet.height())*next.sheet.width()>1024*64)
        fail("Expected an indexed sheet of at most 1024 whole tiles: " + out.tiles);
    out.tileCount = next.sheet.height()/8 * (next.sheet.width()/8);
    for (int i = 0; i < 2; ++i)
        next.colors[i] = readPalette(resolve(root, out.palettes[i]));
    const int count = out.width * out.height;
    for (int layer = 0; layer < 3; ++layer) {
        auto &bytes = next.originalLayers[layer];
        bytes.clear();
        out.cells[layer].fill(0x03ff, count);
        if (out.layers[layer].isEmpty()) continue;
        bytes = read(resolve(root, out.layers[layer]));
        if (bytes.size() != count * 2)
            fail("Wrong layer length: " + out.layers[layer]);
        qFromLittleEndian<quint16>(bytes.constData(), count, out.cells[layer].data());
    }
    next.readTerrain(it.value());
    *this = std::move(next);
}

void Project::readTerrain(const Definition &def)
{
    originalGrid.clear();
    gridFile.clear();
    originalTerrain.clear();
    gridTokens.clear();
    map.attributes.clear();
    map.grid.clear();
    map.otherGrids.clear();
    originalOthers.clear();
    if (map.terrain.isEmpty()) return;
    originalTerrain = read(resolve(root, map.terrain));
    if (mapSources.terrainRecords.contains(map.terrain)) {
        const auto record=QJsonDocument::fromJson(originalTerrain).object();
        if (record!=mapSources.terrainRecords.value(map.terrain)) fail("Rescan changed terrain: "+map.terrain);
        for (const auto &value:MapSources::attributeRows(record)) {
            const auto attr=value.toObject();
            map.attributes.append(Terrain{attr.value("blocksMovement").toBool(),attr.value("water").toBool(),
                attr.value("step").toString(),attr.value("interact").toString()});
        }
        savedAttributes=map.attributes.size();
        if (mapSources.inlineGrids.contains(map.terrain)) {
            const auto grids=mapSources.inlineGrids.value(map.terrain);
            gridFile=map.terrain;
            const auto key=mapSources.gridKey(map.terrain,region);
            originalGrid=grids.value(key);
            map.otherGrids=grids;
            map.otherGrids.remove(key);
        } else {
            const auto files=mapSources.terrainGrids.value(map.terrain);
            gridFile=files.value(region,files.value(QString()));
            originalGrid=read(resolve(root,gridFile));
            for (auto it=files.cbegin();it!=files.cend();++it)
                if (it.value()!=gridFile) map.otherGrids[it.key()]=read(resolve(root,it.value()));
        }
        originalOthers=map.otherGrids;
        if (originalGrid.size()!=map.width*map.height) fail("Unexpected grid size: "+gridFile);
        for (unsigned char index:originalGrid) {
            if (index>=savedAttributes) fail("Invalid terrain index: "+gridFile);
            map.grid.append(index);
        }
        return;
    }
    const auto data = mapSources.active(originalTerrain,map.terrain);
    auto reject = [&]{ fail("Unsupported terrain data: " + map.terrain); };
    const QRegularExpression header(R"(\bFieldRenderTileAttributes\s+const\s+)" +
        def.attributes + R"(\s*\[\]\s*=\s*\{)");
    auto table = header.match(data);
    if (!table.hasMatch()) reject();
    qsizetype pos = table.capturedEnd();
    auto take = [&](const QRegularExpression &pattern) {
        const auto m = pattern.match(data,pos,QRegularExpression::NormalMatch,
                                    anchorAtOffset);
        if (!m.hasMatch()) reject();
        pos = m.capturedEnd();
        return m;
    };
    static const QRegularExpression attr(
        R"(\s*\{\s*\{\s*(false|true)\s*,\s*(false|true)\s*,\s*(\w+)\s*,\s*(\w+)\s*\}\s*\}\s*,?)");
    static const QRegularExpression close(R"(\s*\}\s*;)");
    auto script = [&](const QString &s) -> QString {
        if (s == "0x0000" || s == "0" || s == "EventScript_None") return {};
        if (s.isEmpty() || s.front().isDigit()) reject();
        return s;
    };
    while (true) {
        auto m = attr.match(data,pos,QRegularExpression::NormalMatch,
                            anchorAtOffset);
        if (!m.hasMatch()) break;
        map.attributes.append({m.captured(1)=="true",m.captured(2)=="true",
                               script(m.captured(3)),script(m.captured(4))});
        pos = m.capturedEnd();
    }
    savedAttributes=map.attributes.size();
    appendAt=pos;
    needsComma=data.at(pos-1)!=',';
    take(close);
    if (originalTerrain.mid(table.capturedStart(),pos-table.capturedStart()).contains('#')) appendAt=-1;
    if (map.attributes.isEmpty() || map.attributes.size()>256) reject();
    QRegularExpression grid(R"(\bu8\s+const\s+)" + def.grid +
        R"(\s*\[\]\[(\d+)\]\s*ALIGN\(4\)\s*=\s*\{)");
    auto start = grid.match(data);
    if (!start.hasMatch() || number(start.captured(1)) != map.width) reject();
    pos = start.capturedEnd();
    static const QRegularExpression row(R"(\s*\{)"), cell(R"(\s*(\d+)\s*)"),
        comma(R"(,)"), end(R"(\}\s*,?)");
    for (int y = 0; y < map.height; ++y) {
        take(row);
        for (int x = 0; x < map.width; ++x) {
            auto entry = take(cell);
            int index = number(entry.captured(1));
            if (index < 0 || index >= map.attributes.size()) reject();
            gridTokens.append({entry.capturedStart(1),entry.capturedLength(1)});
            map.grid.append(index);
            if (x + 1 < map.width) take(comma);
        }
        take(end);
    }
    take(close);
}

void Project::paintTile(QImage &image, int x, int y, quint16 entry, int palette) const
{
    const int id = entry & 1023;
    const int bank = entry >> 12;
    if (id == 1023 || id >= sheet.width()/8*(sheet.height()/8) || !bank) return;
    const int columns=sheet.width()/8;
    const int left = id % columns * 8;
    const int top = id / columns * 8;
    const auto *rgb = colors[palette].constData() + (bank - 1) * 16;
    for (int dy = 0; dy < 8; ++dy) {
        const auto *src = sheet.constScanLine(top + ((entry & 0x800) ? 7-dy : dy)) + left;
        auto *dest = reinterpret_cast<QRgb *>(image.scanLine(y + dy)) + x;
        for (int dx = 0; dx < 8; ++dx) {
            const int index = src[(entry & 0x400) ? 7-dx : dx] & 15;
            if (index) dest[dx] = rgb[index];
        }
    }
}

QImage Project::render(int palette, int visibleMask, const QList<QPair<QPoint,QImage>> &sprites) const
{
    if (palette < 0 || palette > 1 || sheet.isNull()) return {};
    QImage image(map.width*8,map.height*8,QImage::Format_ARGB32);
    if (image.isNull()) fail("Image allocation failed");
    image.fill(Qt::transparent);
    for (int z = 0; z < 3; ++z) {
        if (!(visibleMask & (1<<z))) continue;
        const auto &cells = map.cells[z];
        for (int i=0; i<cells.size(); ++i)
            paintTile(image, i%map.width*8, i/map.width*8, cells[i], palette);
        if (z==1 && !sprites.isEmpty()) {
            QPainter painter(&image);
            for (const auto &sprite:sprites) painter.drawImage(sprite.first,sprite.second);
        }
    }
    return image;
}

QImage Project::atlas(int palette, int bank) const
{
    if (palette < 0 || palette > 1 || sheet.isNull() || bank < 1 || bank > 15) return {};
    QImage image(128,((map.tileCount+15)/16)*8,QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    for (int i=0; i<map.tileCount; ++i)
        paintTile(image,i%16*8,i/16*8,quint16(i|(bank<<12)),palette);
    return image;
}

bool Layout::removeAttribute(int index)
{
    if (index<=0 || index>=attributes.size()) return false;
    auto remap=[index](int old){return old==index?0:old-(old>index);};
    for (auto &id:grid) id=remap(id);
    for (auto &cells:otherGrids)
        for (auto &id:cells) id=char(remap(uchar(id)));
    attributes.removeAt(index);
    return true;
}

int Project::eventIndex(const Terrain &entry)
{
    for (int index=0;index<map.attributes.size();++index) {
        const auto &item=map.attributes.at(index);
        if (entry.blocked==item.blocked && entry.water==item.water &&
            entry.step==item.step && entry.interact==item.interact) return index;
    }
    if (map.attributes.size()>=256 || (gridFile.isEmpty() &&
        (appendAt<0 || gridTokens.isEmpty() || appendAt>=gridTokens.first().first)))
        return -1;
    map.attributes.append(entry);
    return map.attributes.size()-1;
}

void Project::save(int layer)
{
    if (layer==-1 && !gridFile.isEmpty()) return saveBinaryTerrain();
    if (layer < -1 || layer > 2 || map.name.isEmpty()) fail("Invalid save request");
    const QString relative = layer == -1 ? map.terrain : map.layers.at(layer);
    if (relative.isEmpty()) fail("This layer has no file");
    const auto path = resolve(root,relative);
    auto &old = layer == -1 ? originalTerrain : originalLayers[layer];
    QByteArray next = old;
    if (layer == -1) {
        if (gridTokens.size() != map.grid.size()) fail("Terrain dimensions changed");
        for (int i=map.grid.size()-1; i>=0; --i) {
            const auto [start, len] = gridTokens.at(i);
            const int n = map.grid.at(i);
            if (n<0 || n>=map.attributes.size()) fail("Invalid terrain index");
            if (number(QString::fromLatin1(old.mid(start,len))) != n)
                next.replace(start,len,QByteArray::number(n));
        }
        int required=savedAttributes;
        for (int index:map.grid) required=qMax(required,index+1);
        if (required>savedAttributes) {
            if (appendAt<0 || appendAt>=gridTokens.first().first) fail("Unsafe terrain table");
            QByteArray rows=needsComma?",":"";
            for (int index=savedAttributes;index<required;++index) {
                const auto &attr=map.attributes.at(index);
                rows+=old.contains("\r\n")?"\r\n":"\n";
                rows+=QString("    { { %1, %2, %3, %4 } },")
                    .arg(attr.blocked?"true":"false",attr.water?"true":"false",
                         attr.step.isEmpty()?"0x0000":attr.step,attr.interact.isEmpty()?"0x0000":attr.interact).toLatin1();
            }
            next.insert(appendAt,rows);
        }
    } else {
        const auto &entries = map.cells[layer];
        if (entries.size()*2 != old.size()) fail("Layer dimensions changed");
        qToLittleEndian<quint16>(entries.constData(),entries.size(),next.data());
    }
    if (next == old) return;
    const auto disk=currentMaps(region);
    const auto current=disk.definitions.value(map.name);
    const auto original=definitions.value(map.name);
    if (disk.mapSources.layoutPaths.value(map.name)!=mapSources.layoutPaths.value(map.name) ||
        current.layout.layers!=map.layers || current.layout.terrain!=map.terrain ||
        current.layout.width!=map.width || current.layout.height!=map.height ||
        current.layout.tiles!=map.tiles || current.grid!=original.grid ||
        current.attributes!=original.attributes || disk.mapSources.defines!=mapSources.defines)
        fail("Resource mapping changed. Rescan before saving: "+map.name);
    if (read(path) != old) fail("Changed on disk. Reopen the project before saving: " + relative);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(next) != next.size() || !file.commit())
        fail(path + ": " + file.errorString());
    if (read(path) != next) fail("Read-back mismatch: " + relative);
    if (layer == -1) {
        const auto attributes=map.attributes;
        readTerrain(definitions.constFind(map.name).value());
        if (attributes.size()>map.attributes.size()) map.attributes=attributes;
    }
    else old = next;
}
