#include "gamenames.h"
#include "language.h"
#include "project.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>

namespace {
QString read(const QString &path)
{
    QFile f(path);
    if (QFileInfo(path).canonicalFilePath()!=path || !f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.readAll());
}

// Only the two switches used by the game's name tables. Unknown branches
// are skipped rather than combining declarations from incompatible builds.
QString active(QString text,bool unify,bool fixes)
{
    if (!text.contains("#if")) return text;
    static const QRegularExpression condition(R"(^#if(n?)def\s+(BUGFIX|UNIFY_REGIONS)$)");
    QString output;
    QList<int> stack{1};
    for (const auto &line:text.split('\n')) {
        auto s=line.trimmed();
        if (s.startsWith("#if")) {
            const auto m=condition.match(s);
            bool on=m.captured(2)=="BUGFIX"?fixes:unify;
            if (!m.captured(1).isEmpty()) on=!on;
            stack.append(stack.last()==1 && m.hasMatch()?int(on):-1);
        } else if (s.startsWith("#else") && stack.size()>1) {
            if (stack.last()!=-1) stack.last()=1-stack.last();
        } else if (s.startsWith("#endif") && stack.size()>1) stack.removeLast();
        else if (stack.last()==1 && !s.startsWith("//")) output+=line+'\n';
    }
    return output;
}

QString normalized(QString id) { return id.remove('_').toLower(); }
}

void GameNames::load(const Project &project)
{
    *this=GameNames{};
    // The later #ifdef UNIFY_REGIONS block implies BUGFIX only in unified builds.
    const auto config=read(project.root+"/include/config.h").section("#ifdef UNIFY_REGIONS",0,0);
    const auto defined=[&](const QString &symbol) {
        return QRegularExpression("(?m)^[ \\t]*#define[ \\t]+"+symbol+"\\b").match(config).hasMatch();
    };
    const bool unified=!project.localization.isEmpty() || defined("UNIFY_REGIONS");
    const bool fixes=unified || defined("BUGFIX");
    const QDir dir(project.root+"/text/"+project.textDirectory());
    const auto source=[&](const QString &file){return active(read(dir.filePath(file)),unified,fixes);};
    static const QRegularExpression calendar(R"(gText_Calendar_SeasonNames\b[^;]*=\s*\{([^}]*)\})");
    static const QRegularExpression literal(R"re("([^"]+)")re");
    const auto body=calendar.match(source("calendar.cc")).captured(1);
    for (auto i=literal.globalMatch(body);i.hasNext();) seasons<<i.next().captured(1).trimmed();
    if (seasons.size()!=4) seasons.clear();

    static const QRegularExpression entry(
        R"re(\bgText_(CharacterName|TownMap|Item_Food|Item_Article)_(\w+)\s*\[\s*\]\s*(?:ALIGN\(\d+\)\s*)?=\s*"([^"\\\r\n]*))re");
    for (const auto &file:dir.entryList({"npc_collection.cc","town_map*.cc","item_*.cc"},QDir::Files)) {
        const auto text=source(file);
        for (auto it=entry.globalMatch(text);it.hasNext();) {
            const auto m=it.next();
            const auto type=m.captured(1),key=m.captured(2),value=m.captured(3).trimmed();
            if (value.isEmpty()) continue;
            if (type=="CharacterName") {
                const auto id=key=="LouOrRuby"?"lou":key=="HarvestGoddess"?"goddess":normalized(key);
                actors[id]=value;
            } else if (type=="TownMap") places[key]=value;
            else if (key.endsWith("_Name")) items[normalized(key.chopped(5))]=value;
        }
    }
}

QString GameNames::item(const QString &id,const Language &ui) const
{
    static const QHash<QString,QString> aliases={{"MOON_DROP","MoonDropGrass"},{"TOY","ToyFlower"},
        {"PINK_CAT","PinkCatGrass"},{"MAGIC_BLUE","BlueMagicGrass"}};
    auto key=id.toLower().replace('_',' ');
    if (!key.isEmpty()) key[0]=key.at(0).toUpper();
    return items.value(normalized(aliases.value(id,id)),ui(key));
}

QString GameNames::season(int index,const Language &ui) const
{
    static const QStringList keys={"Spring","Summer","Fall","Winter","All seasons"};
    const auto value=seasons.value(index);
    return value.isEmpty()?ui(keys.value(index)):value;
}

QString GameNames::layout(QString id,const Language &ui) const
{
    static const QHash<QString,QString> symbols={
        {"farm","PlayerFarmLabel"},{"rose_square","RoseSquareLabel"},
        {"north_side_town","NorthMineralTownLabel"},{"south_side_town","SouthMineralTownLabel"},
        {"mineral_beach","MineralBeachLabel"},{"behind_church","RearChurchLabel"},{"forest","ForestLabel"},
        {"mothers_hill_middle","MothersHillLabel"},{"mothers_hill_summit","MothersHillPeakLabel"},
        {"aja_winery","AjaWineryHours"},{"aja_winery_storage","DukeCellarLabel"},{"inn","DougsInnHours"},
        {"supermarket","SupermarketHours"},{"kai_restaurant","KaiSeasideLodgeHours"},{"zack_house","ZackHouseLabel"},
        {"mineral_clinic","MineralClinicHours"},{"church","ChurchHours"},{"library","MaryLibraryHours"},
        {"basil_house","BasilHouseLabel"},{"poultry_farm_house","PoultryFarmHours"},{"yodel_ranch_house","YodelFarmHours"},
        {"blacksmith","SaibaraBlacksmithHours"},{"gotz_house","WoodcutterHouseHours"},{"mayor_house","MayorHouseLabel"},
        {"ellen_house","EllenHouseLabel"},{"harvest_sprites_hut","HarvestSpritesHomeHours"},
        {"mountain_cottage","MountainCottageLabel"},{"beach_house","SeasideCottageLabel"},{"town_cottage","TownCottageLabel"},
        {"lake_mine","LakeMineLabel"}
    };
    static const QHash<QString,QString> suffixes={{"_1f","%1 1F"},{"_2f","%1 2F"},{"_b1f","%1 B1F"},
        {"_back_room","%1 · Back Room"},{"_entrance","%1 · Entrance"},{"_underground_lake","%1 · Underground Lake"}};
    const auto fallback=ui.mapName(id);
    const bool winter=id.endsWith("_winter");
    if (winter) id.chop(7);
    QString format;
    for (auto i=suffixes.cbegin();i!=suffixes.cend();++i)
        if (id.endsWith(i.key())) { id.chop(i.key().size()); format=i.value(); break; }
    if (id=="mothers_hill_middle") format="%1 · Midway";
    auto label=places.value(symbols.value(id));
    if (label.isEmpty()) return fallback;
    if (!format.isEmpty()) label=ui(format).arg(label);
    if (winter) label=ui("%1 (Winter)").arg(label);
    return label;
}
