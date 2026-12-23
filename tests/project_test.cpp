#include "project.h"
#include "mapfixtures.h"
#include "scenes.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QSet>
#include <iostream>

static void check(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}
static QByteArray bytes(const QString &path)
{
    QFile f(path);
    check(f.open(QIODevice::ReadOnly),"Could not read sample");
    return f.readAll();
}

int main(int argc,char **argv)
{
    QCoreApplication app(argc,argv);
    if (argc!=3) return 2;
    try {
        Project game;
        game.open(app.arguments().at(1),"jp");
        check(game.names.size()==66,"Layout count");
        if (!game.warnings.isEmpty()) std::cerr<<game.warnings.mid(0,8).join("\n").toStdString()<<'\n';
        check(game.warnings.isEmpty(),"Unexpected unresolved references");
        QSet<QString> unique;
        for (const auto &name : game.names) {
            game.load(name);
            const auto &m = game.map;
            unique.insert(m.tiles);
            for (const auto &list : {m.palettes,m.layers})
                for (const auto &file : list) if (!file.isEmpty()) unique.insert(file);
            check(m.width>0 && game.render(0).width()==m.width*8,"Day preview");
            check(game.render(1).height()==m.height*8,"Night preview");
            check(game.atlas(0,1).width()==128,"Atlas");
        }
        check(unique.size()==272,"Base input count");
        const QHash<QString,int> expectedScenes{
            {"farm",7},{"farm_winter",7},{"inn_2f",5},{"supermarket",game.fixedScenes.contains("supermarket")?9:7},{"church",4},
            {"mineral_beach",3},{"mineral_beach_winter",1},{"south_side_town",1},{"south_side_town_winter",1}
        };
        int failures=0;
        for (auto i=expectedScenes.cbegin();i!=expectedScenes.cend();++i) {
            game.load(i.key());
            auto scenes=Scenes::read(game);
            std::cout<<i.key().toStdString()<<": "<<scenes.patches.size()
                     <<" scenes. Unresolved: "<<scenes.unavailable.join(", ").toStdString()<<'\n';
            if (scenes.patches.size()!=i.value()) ++failures;
            for (int j=0;j<scenes.patches.size();++j) {
                const auto original=game.map;
                const auto result=scenes.compose(original,{j});
                check(original.grid==game.map.grid && original.cells[1]==game.map.cells[1],"Preview mutated base");
                if (i.key()=="inn_2f" && scenes.patches.at(j).door.isEmpty()) {
                    const int at=29*result.width+40;
                    check(result.cells[0].at(at)==0x30d6 && result.cells[1].at(at)==0x90ef,"Counter tiles");
                    check(result.attributes[result.grid.at(at)].interact.startsWith("EventScript_0465"),"Counter script");
                }
            }
        }
        check(!failures,"Missing scene");
        game.load("farm");
        const auto &m = game.map;
        const int hive = 44*128+14;
        check(m.cells[0][hive]==0x1ae8 && m.cells[1][hive]==0x4023 && m.cells[2][hive]==0x4028,"Layer words");
        check(m.grid.at(hive)==5 && m.attributes[5].interact.startsWith("EventScript_0154_"),"Beehive");
        check(!game.scriptPath(m.attributes[5].interact).isEmpty() && !game.textPath(m.attributes[5].interact).isEmpty(),"Script paths");
        check(game.users(m.terrain).size()==2 && game.users(m.tiles).size()==3,"Shared assets");
        const auto dest = app.arguments().at(2);
        check(QDir().mkpath(dest),"Fixture path");
        QTemporaryDir tmp(dest+"/project-XXXXXX");
        check(tmp.isValid(),"Fixture");
        auto clone = [&](QString file) {
            const QString path = tmp.filePath(file);
            check(QDir().mkpath(QFileInfo(path).absolutePath()),"mkdir");
            check(QFile::copy(game.root+'/'+file,path),"copy");
        };
        for (const QString file : {"src/map_data.cc","src/map_terrain.cc"}) clone(file);
        for (const auto &file:graphicsUnits(game.root)) clone(file);
        if (!game.mapSources.registry.isEmpty()) {
            clone(game.mapSources.registry);
            clone("include/map_selection.h");
            for (const auto &path:game.mapSources.layoutPaths) clone(path);
            for (const auto &path:game.mapSources.locationPaths) clone(path);
            for (const auto &path:terrainFiles(game.mapSources)) clone(path);
        }
        check(QDir().mkpath(tmp.filePath("data/scripts")),"script dir");
        for (const auto &file : QDir(game.root+"/data/maps").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const auto base="data/maps/"+file+'/';
            for (const auto &inc : QDir(game.root+'/'+base).entryList({"*.inc"},QDir::Files))
                clone(base+inc);
        }
        QSet<QString> copied;
        for (const auto &name : game.names) {
            game.load(name);
            if (!m.terrain.isEmpty() && !copied.contains(m.terrain)) {
                copied.insert(m.terrain);
            }
        }
        for (const auto &file : unique) clone(file);
        Project sample;
        for (const QString region : {"us","eu","de","jp"}) {
            sample.open(tmp.path(),region);
            sample.load("barn_upgrade_1");
            for (int y=6;y<=8;++y)
                check(sample.map.grid.at(y*76+11)==(region=="jp"?3:2),"Regional terrain");
        }
        const auto terrain = tmp.filePath(sample.map.terrain);
        auto original = bytes(terrain);
        int index = 6*76+11;
        sample.map.grid[index]=10;
        sample.save(-1);
        sample.open(tmp.path(),"us");
        sample.load("barn_upgrade_1");
        check(sample.map.grid[index]==2,"US branch changed");
        sample.open(tmp.path(),"jp");
        sample.load("barn_upgrade_1");
        check(sample.map.grid[index]==10,"JP write");
        sample.map.grid[index]=3;
        sample.save(-1);
        check(bytes(terrain)==original,"Terrain round-trip");
        if (sample.mapSources.terrainRecords.contains(sample.map.terrain)) {
            const auto saved=sample.map;
            check(!sample.map.removeAttribute(0),"Index zero must survive deletion");
            check(sample.map.removeAttribute(2),"Delete middle row");
            for (int i=0;i<saved.grid.size();++i) {
                const int id=saved.grid[i];
                check(sample.map.grid[i]==(id==2?0:id-(id>2)),"Remap every cell");
            }
            sample.save(-1);
            for (QString region:{"jp","us","eu","de"}) {
                sample.open(tmp.path(),region);
                sample.load("barn_upgrade_1");
                check(sample.map.grid[index]==(region=="jp"?2:0),"Preserve regional aliases");
                check(sample.map.attributes[2]==saved.attributes[3],"Renumber attribute");
            }
            sample.open(tmp.path(),"jp");
            sample.load("barn_upgrade_1");
            sample.map=saved;
            sample.save(-1);
            check(bytes(terrain)==original,"Undo deletion verbatim");
            sample.map.attributes.append(Terrain{});
            sample.save(-1);
            sample.open(tmp.path(),"jp");
            sample.load("barn_upgrade_1");
            check(sample.map.attributes.size()==saved.attributes.size()+1,"Keep unused new row");
            sample.map=saved;
            sample.save(-1);
            check(bytes(terrain)==original,"Undo addition verbatim");
        }
        sample.load("farm");
        const auto layer = tmp.filePath(sample.map.layers[0]);
        original=bytes(layer);
        sample.map.cells[0][hive]=0x1432;
        sample.save(0);
        QByteArray expected = original;
        expected[2*hive]=0x32;
        expected[2*hive+1]=0x14;
        check(bytes(layer)==expected,"Layer diff");
        sample.load("farm");
        check(sample.map.cells[0][hive]==0x1432,"Layer reload");
        sample.map.cells[0][hive]=0x1ae8;
        sample.save(0);
        check(bytes(layer)==original,"Layer round-trip");
        QFile external(layer);
        check(external.open(QIODevice::Append) && external.write("x",1)==1,"External edit");
        external.close();
        sample.map.cells[0][0]^=1;
        bool blocked=false;
        try { sample.save(0); } catch(const std::runtime_error &) { blocked=true; }
        check(blocked && bytes(layer)==original+'x',"Conflict handling");
        std::cout<<"Verified 66 layouts, 272 inputs, regional terrain and isolated writes.\n";
    } catch(const std::exception &e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
