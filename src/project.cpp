#include "project.h"
#include "scriptformat.h"

#include <QDir>
#include <QFile>
#include <QPainter>
#include <QFileInfo>
#include <QRegularExpression>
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

// Mask inactive branches in place so that offsets still refer to the original bytes.
// Only accept the region tests used by FoMT's terrain tables.
QString activeTerrain(const QByteArray &bytes, const QString &region)
{
    QString source = QString::fromLatin1(bytes);
    if (!source.contains('#'))
        return source;
    const QString symbol = "REGION_" + region.toUpper();
    const QRegularExpression test(R"(^defined\((REGION_(?:JP|US|EU|DE))\)$)");
    bool inside = false, taken = false, enabled = true;
    for (qsizetype begin = 0; begin < source.size();) {
        auto end = source.indexOf('\n', begin);
        if (end < 0)
            end = source.size();
        const auto line = source.mid(begin, end - begin).trimmed();
        if (line.startsWith("#if ") || line.startsWith("#elif ")) {
            if (inside != line.startsWith("#elif "))
                fail("Unsupported terrain directive: " + line);
            inside = true;
            bool match = false;
            for (const auto &term : line.mid(line.indexOf(' ') + 1).split("||")) {
                const auto condition = test.match(term.trimmed());
                if (!condition.hasMatch())
                    fail("Unsupported terrain condition: " + term);
                match |= condition.captured(1) == symbol;
            }
            enabled = match && !taken;
            taken |= match;
        } else if (line == "#endif" && inside) {
            enabled = true;
            inside = taken = false;
        } else if (line.startsWith('#')) {
            fail("Unsupported terrain directive: " + line);
        }
        if (!enabled || line.startsWith('#'))
            source.replace(begin, end - begin, QString(end - begin, ' '));
        begin = end + 1;
    }
    if (inside)
        fail("Unterminated terrain condition");
    return source;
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
    next.localizations=base;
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
    next.index();
    *this = std::move(next);
}

void Project::index()
{
    auto source = [&](const QString &path) {
        return uncomment(QString::fromUtf8(read(resolve(root, path))));
    };
    QHash<QString, QString> assets, terrainFiles;
    const auto graphics = source("src/graphics.c");
    const QRegularExpression resource(
        R"re(\b(\w+)\[\]\s*=\s*INCBIN_U8\("(graphics/maps/[^"]+)"\))re");
    for (auto it = resource.globalMatch(graphics); it.hasNext();) {
        const auto m = it.next();
        if (assets.contains(m.captured(1)))
            fail("Ambiguous graphics symbol: " + m.captured(1));
        assets.insert(m.captured(1), m.captured(2));
    }

    const auto terrain = source("src/map_terrain.cc");
    const QRegularExpression includeTerrain(R"re(#include\s+"(data/maps/[\w./-]+\.inc)")re");
    const QRegularExpression references(R"re(\{\s*\{\s*(?:true|false)\s*,\s*(?:true|false)\s*,\s*(\w+)\s*,\s*(\w+))re");
    QSet<QString> terrainSymbols;
    QMultiHash<QString,QString> triggers;
    const QRegularExpression grid(R"(\bu8\s+const\s+(\w+)\[)");
    for (auto it = includeTerrain.globalMatch(terrain); it.hasNext();) {
        const auto path = it.next().captured(1);
        const auto body = uncomment(activeTerrain(read(resolve(root, path)), region));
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

    const auto maps = source("src/map_data.cc");
    const QRegularExpression layout(R"re(#include\s+"data/maps/([\w/-]+)/layout\.inc")re");
    const QRegularExpression separator(R"([\s{},]+)");
    for (auto it = layout.globalMatch(maps); it.hasNext();) {
        const auto name = it.next().captured(1);
        const auto data = source("data/maps/" + name + "/layout.inc").split(separator, Qt::SkipEmptyParts);
        if (data.size() != 14 || definitions.contains(name))
            fail("Unexpected layout: " + name);
        auto &def = definitions[name];
        auto &item = def.layout;
        item.name = name;
        auto lookup = [&](const QString &key) -> QString {
            if (key == "nullptr")
                return {};
            if (!assets.contains(key))
                fail("Unresolved map resource: " + key);
            return asset(assets.value(key));
        };
        item.tiles = lookup(data[0]);
        for (int i = 1; i < 3; ++i)
            item.palettes.append(lookup(data[i]));
        for (int i = 3; i < 6; ++i)
            item.layers.append(lookup(data[i]));
        def.attributes = data[6];
        def.grid = data[7];
        item.terrain = terrainFiles.value(def.grid);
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
        fail("No layouts found in src/map_data.cc");
    for (const auto &name:names)
        for (const auto &symbol:triggers.values(definitions.value(name).layout.terrain))
            if (!firstTrigger.contains(symbol)) firstTrigger.insert(symbol,name);
    indexScripts(terrainSymbols.values());
}

QString Project::layoutForMap(QString token) const
{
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
            if (h=="fomt_scripts"+format.header || h=="fomt_constants"+format.header ||
                h=="fomt_callables"+format.header || h.startsWith("constants/"))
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
            for (auto m=mapToken.globalMatch(function);m.hasNext();) add(symbol,layoutForMap(m.next().captured()));
            for (auto c=call.globalMatch(function);c.hasNext();) {
                const auto other=c.next().captured(1);
                related[symbol]<<other;
                related[other]<<symbol;
            }
            static const QRegularExpression change(R"(\bChangeMap\s*\(\s*MAP_(\w+))");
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
    for (const auto &symbol:scriptNames) add(symbol,firstTrigger.value(symbol));

    // Native code also binds scripts to map patches, mine cells and fishing areas.
    const QDir src(root+"/src");
    QMultiHash<QString,QString> areas;
    if (src.exists("fishing_area.cc")) {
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
    for (const auto &symbol : terrainSymbols)
        if (!sources.contains(symbol)) warnings<<"Missing terrain script: "+symbol;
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
        if (item.terrain == relative || item.tiles == relative || item.layers.contains(relative)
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
    originalTerrain.clear();
    gridTokens.clear();
    map.attributes.clear();
    map.grid.clear();
    if (map.terrain.isEmpty()) return;
    originalTerrain = read(resolve(root, map.terrain));
    auto data = activeTerrain(originalTerrain, region);
    // Preserve the byte range of each integer, including around comments.
    static const QRegularExpression comments(R"(//[^\n]*|/\*[\s\S]*?\*/)");
    auto raw = data;
    for (auto i = comments.globalMatch(raw); i.hasNext();) {
        const auto m = i.next();
        data.replace(m.capturedStart(),m.capturedLength(),QString(m.capturedLength(),' '));
    }
    auto reject = [&]{ fail("Unsupported terrain data: " + map.terrain); };
    const QRegularExpression header(R"(\bFieldRenderTileAttributes\s+const\s+)" +
        def.attributes + R"(\s*\[\]\s*=\s*\{)");
    auto table = header.match(data);
    if (!table.hasMatch()) reject();
    qsizetype pos = table.capturedEnd();
    auto take = [&](const QRegularExpression &pattern) {
        const auto m = pattern.match(data,pos,QRegularExpression::NormalMatch,
                                    QRegularExpression::AnchorAtOffsetMatchOption);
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
                            QRegularExpression::AnchorAtOffsetMatchOption);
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

int Project::eventIndex(const Terrain &entry)
{
    for (int index=0;index<map.attributes.size();++index) {
        const auto &item=map.attributes.at(index);
        if (entry.blocked==item.blocked && entry.water==item.water &&
            entry.step==item.step && entry.interact==item.interact) return index;
    }
    if (map.attributes.size()>=256 || appendAt<0 || gridTokens.isEmpty() || appendAt>=gridTokens.first().first)
        return -1;
    map.attributes.append(entry);
    return map.attributes.size()-1;
}

void Project::save(int layer)
{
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
