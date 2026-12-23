#include "project.h"
#include "mapfixtures.h"
#include "preferences.h"
#include "scenes.h"
#include <QCoreApplication>
#include "scriptformat.h"
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

static void check(bool ok,const QString &message)
{
    if (!ok) throw std::runtime_error(message.toStdString());
}

// Every write targets a disposable copy, including registry and preprocessor tests.
static void exercise(const Project &game,const QString &base)
{
    check(QDir().mkpath(base),base);
    QTemporaryDir tmp(base+"/sources-XXXXXX");
    check(tmp.isValid(),base);
    const auto root=tmp.path();
    settingsFile=tmp.filePath("settings.ini");
    auto copy=[&](QString path) {
        const auto to=tmp.filePath(path);
        check(QDir().mkpath(QFileInfo(to).absolutePath()) && QFile::copy(game.root+'/'+path,to),path);
    };
    auto read=[&](QString path) {
        QFile f(tmp.filePath(path));
        check(f.open(QIODevice::ReadOnly),path);
        return f.readAll();
    };
    auto put=[&](QString path,QByteArray body) {
        QFile f(tmp.filePath(path));
        check(f.open(QIODevice::WriteOnly) && f.write(body)==body.size(),path);
    };
    const ScriptFormat format(game.root);
    copy(format.table);
    copy("include/map_selection.h");
    copy("include/map_terrain.hh");
    copy("graphics_file_rules.mk");
    for (auto dir:{"data/scripts","text/jp/script","text/us/script","src/parts"})
        check(QDir().mkpath(tmp.filePath(dir)),dir);
    for (auto dir:{"data/maps","graphics/maps"}) {
        QDirIterator it(game.root+'/'+dir,{"*.inc","*.map","*.pal","*.bmp","*.terrain.json"},QDir::Files,QDirIterator::Subdirectories);
        while (it.hasNext()) copy(it.next().mid(game.root.size()+1));
    }
    QSet<QString> units;
    for (const auto &unit:graphicsUnits(game.root)) units.insert(unit);
    if (QFileInfo::exists(game.root+"/Makefile")) copy("Makefile");
    for (const auto &owner:game.mapSources.terrainOwners) units.insert(owner);
    int count=0;
    for (const auto &unit:units)
        check(QFile::copy(game.root+'/'+unit,tmp.filePath("src/parts/unit"+QString::number(++count)+"."+QFileInfo(unit).completeSuffix())),unit);
    check(QFile::copy(game.root+'/'+game.mapSources.layoutFile,tmp.filePath("src/registry.cc")),root);
    if (!game.mapSources.registry.isEmpty()) {
        copy(game.mapSources.registry);
        for (const auto &path:game.mapSources.layoutPaths) copy(path);
        for (const auto &path:game.mapSources.locationPaths) copy(path);
        for (const auto &path:terrainFiles(game.mapSources)) copy(path);
    }

    Project p;
    p.open(root,"us");
    const auto names=p.names;
    if (p.mapSources.inlineGrids.contains(p.mapSources.terrainPaths.value("farm"))) {
        p.load("farm");
        const auto file=p.map.terrain;
        const auto original=read(file);
        const auto rows=QJsonDocument::fromJson(original).object().value("attributes").toObject();
        if (!rows.isEmpty()) {
            check(rows.size()>10,"Expected a two-digit terrain index");
            for (int i:{9,10}) {
                const auto row=rows.value(QString::number(i)).toObject();
                const auto &attr=p.map.attributes.at(i);
                check(attr.step==row.value("step").toString() && attr.interact==row.value("interact").toString()
                      && attr.blocked==row.value("blocksMovement").toBool(),"Numeric terrain indexing");
            }
            for (QByteArray bad:{"8","254","09","-1","256","a"}) {
                auto content=original;
                content.replace("\"9\":","\""+bad+"\":");
                put(file,content);
                bool rejected=false;
                try { Project invalid; invalid.open(root,"us"); }
                catch (const std::exception &e) {
                    rejected=QByteArray(e.what()).contains(bad=="8"?"duplicate attribute ID":
                        bad=="254"?"missing attribute ID":"invalid attribute ID");
                }
                check(rejected,QString("Accepted terrain key %1").arg(QString::fromLatin1(bad)));
            }
            put(file,original);
            const auto first=p.map.grid.first();
            p.map.grid[0]=first==9?10:9;
            p.save(-1);
            p.map.grid[0]=first;
            p.save(-1);
            check(read(file)==original,"Inline terrain formatting changed");
            if (p.regions.contains("de") && p.regions.contains("us")) {
                auto data=QJsonDocument::fromJson(original).object();
                const auto grid=data.value("grid");
                QJsonObject variants{{"jp",grid},{"us",grid},{"eu","us"},{"de","us"}};
                data["grid"]=variants;
                put(file,QJsonDocument(data).toJson());
                Project shared;
                shared.open(root,"de");
                shared.load("farm");
                shared.map.grid[0]=first==9?10:9;
                shared.save(-1);
                const auto saved=QJsonDocument::fromJson(read(file)).object()["grid"].toObject();
                check(saved["jp"]==grid && saved["us"]!=grid && saved["eu"]=="us" && saved["de"]=="us",
                      "Regional terrain alias overwritten");
                for (const QString target:{"eu","xxx",""}) {
                    variants["de"]=target;
                    if (target.isEmpty()) variants.remove("de");
                    data["grid"]=variants;
                    put(file,QJsonDocument(data).toJson());
                    bool rejected=false;
                    try { Project invalid; invalid.open(root,"de"); }
                    catch (const std::exception &e) { rejected=QByteArray(e.what()).contains("grid"); }
                    check(rejected,"Invalid regional terrain reference");
                }
                put(file,original);
            }
        }
    }
    QString bare;
    for (const auto &name:names) {
        p.load(name);
        if (p.map.terrain.isEmpty()) bare=name;
    }
    check(!bare.isEmpty(),"Missing preview layout");
    for (const auto &name:QStringList{"farm",bare}) {
        p.load(name);
        const auto original=p.map;
        const QString id=name==bare?"extra_intro":"extra_room";
        p.duplicateLayout(id);
        check(p.map.name==id && p.map.terrain.isEmpty()==original.terrain.isEmpty(),"Duplicate");
        for (int i=0;i<3;++i)
            check(p.map.cells[i]==original.cells[i] && p.map.layers[i].isEmpty()==original.layers[i].isEmpty(),"Layer");
        p.removeLayout();
        check(p.names==names,"Unregister");
    }
    // Exercise the generated-include contract without creating a build tree.
    if (game.mapSources.registry.isEmpty()) {
        QJsonObject layouts;
        for (const auto &name:names) {
            const auto f=game.mapSources.fields(game.root,name);
            auto ref=[&](int i){return f[i]=="nullptr"?QJsonValue(QJsonValue::Null):QJsonValue(f[i]);};
            const QJsonObject obj{{"tiles",ref(0)},{"palettes",QJsonArray{ref(1),ref(2)}},
                {"layers",QJsonArray{ref(3),ref(4),ref(5)}},{"terrainAttributes",ref(6)},
                {"terrainGrid",ref(7)},{"width",f[8].toInt(nullptr,0)},{"height",f[9].toInt(nullptr,0)},
                {"environment",ref(10)}};
            const auto path=name+"/layout.json";
            layouts.insert("MAP_DATA_"+name.toUpper(),path);
            put("data/maps/"+path,QJsonDocument(obj).toJson());
        }
        put("data/maps/registry.json",QJsonDocument(QJsonObject{{"layouts",layouts}}).toJson());
        auto registry=read("src/registry.cc");
        auto start=registry.indexOf("#include \"data/maps/");
        auto end=registry.indexOf("};",start);
        check(start>=0 && end>start,"Legacy registry");
        registry.replace(start,end-start,"#include \"generated/maps/layouts.inc\"\n");
        put("src/registry.cc",registry);
    }
    const QString registryPath="data/maps/registry.json";
    const auto registryBefore=read(registryPath);
    auto manifest=QJsonDocument::fromJson(registryBefore).object();
    auto paths=manifest.value("layouts").toObject();
    const QString nested="sample/layouts/normal/layout.json";
    check(QDir().mkpath(tmp.filePath("data/maps/sample/layouts/normal")),nested);
    put("data/maps/"+nested,read("data/maps/"+paths.value("MAP_DATA_FARM").toString()));
    paths.insert("MAP_DATA_FARM",nested);
    manifest.insert("layouts",paths);
    manifest.insert("locations",QJsonArray{"sample/map.json","alternate.json"});
    const QByteArray season=R"({"map":"MAP_SAMPLE","layout":"MAP_DATA_FARM","winter":"MAP_DATA_FARM_WINTER"})";
    const QByteArray house=R"({"map":"MAP_OTHER","layout":"MAP_DATA_FARMHOUSE","upgrade":"house","levels":{"1":"MAP_DATA_FARMHOUSE_UPGRADE_1","2":"MAP_DATA_FARMHOUSE_UPGRADE_2"}})";
    put("data/maps/sample/map.json",season);
    put("data/maps/alternate.json",house);
    put(registryPath,QJsonDocument(manifest).toJson());
    p.open(root,"us");
    check(p.names==names && p.layoutForMap("MAP_SAMPLE",true)=="farm_winter" &&
          p.layoutForMap("MAP_OTHER",false,2)=="farmhouse_upgrade_2","Location indexing");
    p.load("farm");
    p.duplicateLayout("second_test");
    check(read("src/registry.cc").contains("gMapSecondTestTilemapLayer0Lz") &&
          read("include/map_terrain.hh").contains("gMapSecondTestTerrainAttributes") &&
          !read("src/registry.cc").contains("fomtmap second_test"),"Native layout symbols");
    const auto width=p.map.width;
    p.extendLayout(width+2,p.map.height+2);
    check(p.map.width==width+2,"JSON resize");
    check(p.mapSources.layoutPaths.value("second_test")=="data/maps/second_test/layouts/normal/layout.json","Grouping");
    auto blocked=[&]{
        try { p.removeLayout(); } catch (const std::exception &e) {
            return QString::fromUtf8(e.what()).contains("-> second_test");
        }
        return false;
    };
    p.redirectLocation("MAP_SAMPLE","second_test","farm_winter",{});
    check(p.layoutForMap("MAP_SAMPLE")=="second_test" && blocked(),"Normal reference");
    p.redirectLocation("MAP_SAMPLE","farm","second_test",{});
    check(p.seasonalLayout("farm",true)=="second_test" && blocked(),"Winter reference");
    p.redirectLocation("MAP_SAMPLE","farm","farm_winter",{});
    p.redirectLocation("MAP_OTHER","farmhouse",{},{{1,"second_test"},{2,"farmhouse_upgrade_2"}});
    check(p.locationForLayout("second_test")=="MAP_OTHER" && blocked(),"Upgrade reference");
    p.redirectLocation("MAP_OTHER","farmhouse",{},{{1,"farmhouse_upgrade_1"},{2,"farmhouse_upgrade_2"}});
    check(read("data/maps/sample/map.json")==season && read("data/maps/alternate.json")==house,"Location round trip");
    p.removeLayout();
    check(p.names==names,"JSON unregister");
    put(registryPath,registryBefore);
    p.open(root,"us");
    p.load("farm");
    const auto event=p.newEvent("Sample",{});
    if (!p.mapSources.terrainPaths.isEmpty()) {
        const auto old=p.map.grid[0];
        const auto id=p.eventIndex({true,false,{},event});
        check(id>=0,"Append terrain event");
        p.map.grid[0]=id;
        p.save(-1);
        check(p.eventSites.value(event).join(',').contains("terrain.json"),"Terrain event source");
        p.load("farm_winter");
        check(p.map.attributes.at(p.map.grid[0]).interact==event,"Shared terrain event");
        p.map.grid[0]=old;
        p.save(-1);
        p.load("farm");
    }
    check(read("data/scripts/"+event+format.source).contains(format.headers().first().toLatin1()),event);
    check(!p.textPath(event).isEmpty(),event);
    const QString folder="data/maps/shared/doors/";
    check(QDir().mkpath(tmp.filePath(folder)),folder);
    const auto doorFile=folder+"sample.json";
    const QByteArray data=QByteArray(R"({
        "layout":"MAP_DATA_FARM", "door":"DOOR_SAMPLE",
        "originTiles":[1, 2], "sizeTiles":[2,1], "layer":1,
        "closed":{"tilemap":"a.map","terrain":"blocked","interact":")")+event.toUtf8()+R"("},
        "open":{"tilemap":"b.map","terrain":"clear"}, "extension":123
    })";
    put(doorFile,data);
    put(folder+"a.map",QByteArray::fromHex("01100210"));
    put(folder+"b.map",QByteArray::fromHex("03100410"));
    p.open(root,"us");
    p.load("farm");
    const auto script=read(p.scriptPath(event).mid(root.size()+1));
    check(p.eventMaps.value(event).value(0)=="farm" && p.eventSites.value(event).join("").contains(doorFile),event);
    const auto scenes=Scenes::read(p);
    check(scenes.patches.size()==2,"Door pair");
    for (int i=0;i<2;++i) {
        const auto view=scenes.compose(p.map,{i});
        const auto at=view.width*2+1;
        const auto attr=view.attributes.at(view.grid.at(at));
        check(view.cells[1][at]==0x1001+i*2 && attr.blocked==!i &&
              attr.interact==(i?QString():event),"Door preview");
    }
    p.moveDoor("DOOR_SAMPLE",{3,4});
    check(read(doorFile)==QByteArray(data).replace("[1, 2]","[3, 4]") &&
          read(p.scriptPath(event).mid(root.size()+1))==script,"Isolated door edit");
    check(p.doors.value("DOOR_SAMPLE").area.topLeft()==QPoint(3,4),"Door readback");
    put(doorFile,data);
    bool stale=false;
    try { p.moveDoor("DOOR_SAMPLE",{7,8}); } catch (const std::exception &) { stale=true; }
    check(stale && read(doorFile)==data,"Stale door edit");
    put(doorFile,QByteArray(data).replace("\"clear\"","\"preserve\""));
    p.open(root,"us");
    p.load("farm");
    const auto bathroom=Scenes::read(p);
    check(bathroom.patches[0].dictionary.first().interact==event &&
          bathroom.patches[1].grid.isEmpty(),"Preserve open terrain");
    put(folder+"c.map",QByteArray::fromHex("05100610"));
    put(folder+"d.map",QByteArray::fromHex("07100810"));
    put(doorFile,R"({
        "layout":"MAP_DATA_FARM", "door":"DOOR_SAMPLE",
        "originTiles":[1,2], "sizeTiles":[2,1], "layer":1,
        "closed":{"tilemap":"a.map","terrain":"preserve"},
        "open":{"tilemap":"b.map","terrain":"preserve"},
        "winter":{"layout":"MAP_DATA_FARM_WINTER",
                  "closed":{"tilemap":"c.map","terrain":"preserve"},
                  "open":{"tilemap":"d.map","terrain":"preserve"}}
    })");
    p.open(root,"us");
    for (const QString name:{"farm","farm_winter"}) {
        p.load(name);
        const auto pair=Scenes::read(p);
        check(pair.patches.size()==2,"Seasonal pair");
        for (int i=0;i<2;++i) {
            const auto view=pair.compose(p.map,{i});
            check(view.cells[1][2*view.width+1]==(name=="farm"?0x1001:0x1005)+2*i &&
                  view.grid==p.map.grid && view.attributes.size()==p.map.attributes.size() &&
                  pair.patches[i].dictionary.isEmpty(),"Seasonal tiles without terrain overrides");
        }
    }
    p.moveDoor("DOOR_SAMPLE",{4,5});
    p.load("farm");
    check(Scenes::read(p).patches.first().area.topLeft()==QPoint(4,5),"Shared seasonal position");
    for (auto bad:{QByteArray(data).replace("a.map","../a.map"),QByteArray(data).replace("[1, 2]","[999, 1]")}) {
        put(doorFile,bad);
        bool rejected=false;
        try { p.open(root,"us"); } catch (const std::exception &) { rejected=true; }
        check(rejected,"Unsafe door accepted");
    }
    check(QFile::remove(tmp.filePath(doorFile)),doorFile);
    p.open(root,"us");
    p.load("farm");
    p.removeEvent(event);

    const auto layer=p.map.layers.first();
    const auto symbol=p.mapSources.fields(root,"farm").at(3);
    const auto entry=p.mapSources.graphics.value(symbol);
    auto file=read(entry.source);
    const int pos=file.indexOf(symbol.toLatin1()+"[]");
    check(pos>=0,symbol);
    const auto start=file.lastIndexOf('\n',pos)+1;
    const auto line=file.mid(start,file.indexOf(';',pos)-start+1);
    file.replace(start,line.size(),"#include \"layer.inc\"");
    put(entry.source,file);
    const QString part="src/parts/layer.inc";
    const auto alternate=layer.chopped(4)+"_alternate.map";
    put(alternate,read(layer));
    auto jp=line;
    jp.replace(layer.toLatin1(),alternate.toLatin1());
    put(part,"#if 0\n"+line+"\n#elif defined(REGION_JP)\n"+jp+"\n#else\n"+line+"\n#endif\n");
    p.open(root,"jp");
    p.load("farm");
    check(p.map.layers.first()==alternate && p.mapSources.graphics.value(symbol).source==part,part);
    const auto before=read(layer);
    p.map.cells[0][0]^=1024;
    const auto value=p.map.cells[0][0];
    p.save(0);
    p.open(root,"jp");
    p.load("farm");
    check(p.map.cells[0][0]==value && read(layer)==before,alternate);
    p.open(root,"us");
    p.load("farm");
    check(p.map.layers.first()==layer,layer);
    const auto tag=layer.chopped(4)+".us.map";
    put(tag,before);
    p.map.cells[0][0]^=1024;
    bool refused=false;
    try { p.save(0); }
    catch (const std::exception &e) { refused=QByteArray(e.what()).contains("mapping changed"); }
    check(refused && read(layer)==before,"Stale regional mapping");
    p.open(root,"us");
    p.load("farm");
    check(p.map.layers.first()==tag,tag);
    check(QDir().mkpath(tmp.filePath("text/custom/script")),"Language pack");
    put("text/custom/localization.mk","LANGUAGE_CODE := JP\n");
    const auto localized=layer.chopped(4)+".custom.map";
    put(localized,before);
    p.open(root,"us","custom");
    p.load("farm");
    const bool packs=read("graphics_file_rules.mk").contains("GFX_TAGS");
    check(p.map.layers.first()==(packs?localized:tag),"Asset selection");
    p.map.cells[0][0]^=1024;
    p.save(0);
    check(read(layer)==before && read(packs?localized:tag)!=before,"Localized write");
    // Reuse one attribute in many cells, then edit only the selected one.
    if (!p.mapSources.inlineGrids.isEmpty()) {
        p.open(root,"jp");
        p.load("farm");
        const auto base=p.map.grid;
        const auto entry=p.map.attributes.at(base.at(0));
        for (int mode=0;mode<4;++mode) {
            auto changed=entry;
            if (mode==0) changed.blocked=!entry.blocked;
            if (mode==1) changed.water=!entry.water;
            if (mode==2) changed.step=entry.step.isEmpty()?"EventScript_TestStep":"";
            if (mode==3) changed.interact=entry.interact.isEmpty()?"EventScript_TestInteract":"";
            const auto id=p.eventIndex(changed);
            check(id>=0 && id==p.eventIndex(changed),"Terrain dictionary reuse");
            p.map.grid[0]=id;
            p.save(-1);
            p.load("farm");
            const auto attr=p.map.attributes.at(p.map.grid[0]);
            check(p.map.grid.mid(1)==base.mid(1) && attr.blocked==changed.blocked && attr.water==changed.water &&
                  attr.step==changed.step && attr.interact==changed.interact,"Independent terrain fields");
            const auto original=p.map.attributes.at(base.at(0));
            check(original.blocked==entry.blocked && original.water==entry.water &&
                  original.step==entry.step && original.interact==entry.interact,"Shared dictionary changed");
        }
    }
    const QString fileName="data/maps/farm/scenes/trial.json";
    check(QDir().mkpath(tmp.filePath("data/maps/farm/scenes")),fileName);
    const QByteArray scene=R"({"patches":[{"symbol":"gTestPatch","sizeTiles":[1,1],"layers":[null,"gTestLayer",null],"terrainAttributes":null,"terrainGrid":null}],"placements":[{"id":"TEST","layout":"MAP_DATA_FARM","originTiles":[1,2],"patches":["gTestPatch"]}]})";
    put("src/test_layer.c",R"(const u16 gTestLayer[] = INCBIN_U16("data/maps/farm/scenes/trial.map");)");
    put("data/maps/farm/scenes/trial.map",QByteArray::fromHex("0120"));
    put(fileName,scene);
    p.open(root,"us");
    p.load("farm");
    p.moveScene("TEST",{4,5});
    check(read(fileName)==QByteArray(scene).replace("[1,2]","[4,5]"),"Unrelated scene edits");
    p.flipSceneCell("TEST","gTestPatch",1,{0,0},true,false);
    check(read("data/maps/farm/scenes/trial.map")==QByteArray::fromHex("0124"),"Scene flip");
    const QString terrainPath="data/maps/farm/scenes/trial/test.terrain.json";
    check(QDir().mkpath(QFileInfo(tmp.filePath(terrainPath)).path()),terrainPath);
    put(terrainPath,R"({"attributesSymbol":"testAttrs","gridSymbol":"testGrid",
        "attributes":{"0":{"blocksMovement":false,"water":false,"step":null,"interact":null}},
        "grid":[[0],[0]]})");
    put("src/test_scene.cc","#include \"generated/maps/farm/scenes/trial/test.terrain.inc\"\n");
    auto withTerrain=QByteArray(scene).replace("\"terrainAttributes\":null","\"terrainAttributes\":\"testAttrs\"")
                                     .replace("\"terrainGrid\":null","\"terrainGrid\":\"testGrid\"");
    put(fileName,withTerrain);
    p.open(root,"us");
    p.load("farm");
    p.setSceneTerrain("TEST","gTestPatch",{0,0},{true,false,{},{}});
    const auto changed=QJsonDocument::fromJson(read(terrainPath)).object();
    check(changed["grid"].toArray()==QJsonArray{QJsonArray{1},QJsonArray{0}} &&
          changed["attributes"].toObject().size()==2,"Scene terrain cropped or merged");
    p.setSceneTerrain("TEST","gTestPatch",{0,0},{false,false,{},{}});
    check(QJsonDocument::fromJson(read(terrainPath)).object()["attributes"].toObject().size()==2,"Scene attribute reuse");
    for (auto bad:{QByteArray(withTerrain).replace("testGrid","missingGrid"),
                   QByteArray(scene).replace("gTestLayer","gMissingLayer"),
                   QByteArray(scene).replace("[\"gTestPatch\"]","[\"gMissingPatch\"]"),
                   QByteArray(scene).replace("MAP_DATA_FARM","MAP_DATA_BAD"),
                   QByteArray(scene).replace("[1,2]","[255,255]")}) {
        put(fileName,bad);
        bool rejected=false;
        try { Project invalid; invalid.open(root,"us"); }
        catch (const std::exception &e) { rejected=QByteArray(e.what()).contains("trial.json"); }
        check(rejected,"Invalid scene accepted");
    }
    put(fileName,scene);

    std::cout<<"Registration, event, split sources and regional edits OK"<<std::endl;
    put("src/conflict.c",line);
    try { p.open(root,"us"); }
    catch (const std::exception &e) {
        const QByteArray msg=e.what();
        check(msg.contains("conflict.c:") && msg.contains("layer.inc:"),e.what());
        return;
    }
    check(false,"Duplicate accepted");
}

int main(int argc,char **argv)
{
    QCoreApplication app(argc,argv);
    if (argc!=3) return 2;
    try {
        Project game;
        for (const auto &region:{"jp","us"}) {
            game.open(app.arguments().at(1),region);
            for (const auto &door:game.doors)
                check(!game.warnings.contains("Missing terrain script: "+door.id+"_INTERACT"),door.id);
            int bare=0;
            for (const auto &name:game.names) {
                game.load(name);
                if (game.map.terrain.isEmpty()) ++bare;
                check(game.render(0).size()==QSize(game.map.width*8,game.map.height*8),name);
            }
            game.load("farm");
            std::cout<<region<<" layouts="<<game.names.size()<<" bare="<<bare
                     <<" scenes="<<Scenes::read(game).patches.size()
                     <<" scripts="<<game.scripts().size()<<std::endl;
        }
        exercise(game,app.arguments().at(2));
    } catch (const std::exception &e) {
        std::cerr<<e.what()<<std::endl;
        return 1;
    }
}
