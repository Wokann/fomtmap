#include "mapsources.h"

#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <stdexcept>

namespace {
using Regex = QRegularExpression;
[[noreturn]] void fail(const QString &text)
{
    throw std::runtime_error(text.toUtf8().constData());
}

QByteArray input(const QString &root, const QString &path)
{
    const QString full=root+'/'+path;
    if (QFileInfo(full).canonicalFilePath()!=full) fail("Missing or external project file: "+path);
    QFile f(full);
    if (!f.open(QIODevice::ReadOnly)) fail(full+": "+f.errorString());
    auto bytes=f.readAll();
    if (f.error()!=QFile::NoError) fail(full+": "+f.errorString());
    return bytes;
}

// Only interpret build switches with known semantics. Never invoke the project's
// compiler or Makefile. An unknown switch must not choose an asset for writing.
bool condition(QString expression,const QSet<QString> &defines,const QString &location)
{
    expression=expression.trimmed();
    int depth=0, conjunction=-1;
    for (int i=0;i<expression.size();++i) {
        const auto c=expression.at(i);
        if (c=='(') ++depth;
        if (c==')') --depth;
        if (depth || i+1>=expression.size()) continue;
        if (expression.mid(i,2)=="||")
            return condition(expression.left(i),defines,location) ||
                   condition(expression.mid(i+2),defines,location);
        if (expression.mid(i,2)=="&&") conjunction=i;
    }
    if (conjunction>=0)
        return condition(expression.left(conjunction),defines,location) &&
               condition(expression.mid(conjunction+2),defines,location);
    if (expression.startsWith('!')) return !condition(expression.mid(1),defines,location);
    if (expression.startsWith('(') && expression.endsWith(')'))
        return condition(expression.mid(1,expression.size()-2),defines,location);
    if (expression=="0" || expression=="1") return expression=="1";
    static const Regex macro(R"(^(?:defined\s*(?:\(\s*(\w+)\s*\)|\s+(\w+))|(\w+))$)");
    const auto m=macro.match(expression);
    const auto key=m.captured(1)+m.captured(2)+m.captured(3);
    if (key.startsWith("REGION_") || key.startsWith("LANGUAGE_") ||
        key=="LOCALIZED_BUILD" || key=="UNIFY_REGIONS" || defines.contains(key))
        return defines.contains(key);
    fail("Unsupported resource condition in "+location+": "+expression);
}

}

// Keep original byte offsets for terrain edits and diagnostic line numbers.
QString MapSources::active(const QByteArray &bytes,const QString &path) const
{
    QString text=QString::fromLatin1(bytes);
    static const Regex comments(R"re("(?:\\.|[^"\\])*"|//[^\n]*|/\*[\s\S]*?\*/)re");
    const auto raw=text;
    for (auto it=comments.globalMatch(raw);it.hasNext();) {
        auto m=it.next();
        if (m.captured().startsWith('"')) continue;
        for (auto i=m.capturedStart();i<m.capturedEnd();++i)
            if (text.at(i)!='\n') text[i]=' ';
    }
    if (!text.contains('#')) return text;
    static const Regex directive(R"(^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)$)");
    struct Frame {bool parent,taken,otherwise;};
    QVector<Frame> stack;
    bool enabled=true;
    auto lines=text.split('\n');
    for (int i=0;i<lines.size();++i) {
        auto &line=lines[i];
        const auto m=directive.match(line);
        if (!m.hasMatch()) {
            if (!enabled) line.fill(' ');
            continue;
        }
        const QString where=path+":"+QString::number(i+1);
        const auto op=m.captured(1);
        QString arg=m.captured(2).trimmed();
        if (op.startsWith("if")) {
            stack.append(Frame{enabled,false,false});
            if (op=="ifndef") arg="!"+arg;
        }
        if (stack.isEmpty()) fail("Malformed resource condition: "+where);
        if (op=="endif") enabled=stack.takeLast().parent;
        else {
            auto &frame=stack.last();
            if (frame.otherwise) fail("Malformed resource condition: "+where);
            frame.otherwise=op=="else";
            enabled=frame.parent && !frame.taken && (frame.otherwise || condition(arg,defines,where));
            frame.taken|=enabled;
        }
        line.fill(' ');
    }
    if (!stack.isEmpty()) fail("Unterminated resource condition: "+path);
    return lines.join('\n');
}

QString MapSources::authored(const QString &root,const QString &path) const
{
    const auto dot=path.lastIndexOf('.');
    if (dot<=path.lastIndexOf('/')) return path;
    for (const auto &tag:tags) {
        const QString candidate=path.left(dot)+'.'+tag+path.mid(dot);
        if (QFileInfo(root+'/'+candidate).isFile()) return candidate;
    }
    return path;
}

void MapSources::scan(const QString &root,const QString &region,const QString &localization)
{
    *this=MapSources{};
    QString language=localization.isEmpty()?region:localization;
    const auto marker="text/"+language+"/localization.mk";
    if (!localization.isEmpty()) {
        defines<<"LOCALIZED_BUILD"<<"UNIFY_REGIONS";
        if (QFileInfo::exists(root+'/'+marker)) {
            const auto config=QString::fromUtf8(input(root,marker));
            const auto code=Regex(R"((?m)^\s*LANGUAGE_CODE\s*:?=\s*(\w+))").match(config);
            if (code.hasMatch()) language=code.captured(1);
        }
    }
    defines<<("REGION_"+region.toUpper())<<("LANGUAGE_"+language.toUpper());
    const auto rules=QFileInfo::exists(root+"/graphics_file_rules.mk")?
        input(root,"graphics_file_rules.mk"):QByteArray();
    if (rules.contains("REGIONAL_IMAGES") && !rules.contains("GFX_TAGS")) tags<<region;
    else {
        if (!localization.isEmpty()) tags<<localization;
        if (localization.isEmpty() || QFileInfo::exists(root+'/'+marker)) tags<<region;
        tags<<"us"<<"jp";
        tags.removeDuplicates();
    }

    QStringList files;
    if (QFileInfo(root+"/src").canonicalFilePath()!=root+"/src") fail("Missing or external src directory");
    QDirIterator sources(root+"/src",{"*.c","*.cc","*.cpp"},QDir::Files|QDir::NoSymLinks,
                         QDirIterator::Subdirectories);
    const Regex variant(R"(\.(jp|us|eu|de)\.(?:c|cc|cpp)$)");
    while (sources.hasNext()) {
        const auto path=sources.next().mid(root.size()+1);
        const auto suffix=variant.match(path);
        if (!suffix.hasMatch() || suffix.captured(1)==region) files<<path;
    }
    files.sort();
    QHash<QString,QString> units;
    QSet<QString> visited;
    const Regex inc(R"re((?m)^\s*#\s*include\s*"([^"]+\.inc)")re");
    const Regex resource(R"re(\b(\w+)\s*\[\s*\d*\s*\]\s*(?:ALIGN\s*\(\s*\d+\s*\)\s*)?=\s*INCBIN_U8\s*\(\s*"([^"]+)"\s*\))re");
    const Regex tile(R"re(\b(?:const\s+)?u16\s+(?:const\s+)?(\w+)\s*\[\s*\]\s*(?:ALIGN\(\d+\)\s*)?=\s*(?:INCBIN_U16\s*\(\s*"[^"]+"\s*\)|\{[^;]*\})\s*;)re");
    const Regex layout(R"re(#\s*include\s+"data/maps/[\w/-]+/layout\.inc")re");
    for (int j=0;j<files.size();++j) {
        const auto file=files.at(j);
        if (visited.contains(file)) continue;
        visited.insert(file);
        const auto bytes=input(root,file);
        if (!bytes.contains("INCBIN_U8") && !bytes.contains(".inc") &&
            !bytes.contains("INCBIN_U16") &&
            !(bytes.contains("Tilemap") && bytes.contains("u16") &&
              tile.match(QString::fromLatin1(bytes)).hasMatch() &&
              QString::fromLatin1(bytes).contains(Regex(R"(\w*Tilemap\w*\s*\[\s*\]\s*(?:ALIGN\(\d+\)\s*)?=)")))) continue;
        const auto unit=units.value(file,file);
        auto text=active(bytes,file);
        if (layout.match(text).hasMatch() || text.contains("\"generated/maps/layouts.inc\"")) {
            if (!layoutFile.isEmpty()) fail("Multiple layout registries: "+layoutFile+", "+file);
            layoutFile=file;
            layouts=text;
        }
        for (auto i=inc.globalMatch(text);i.hasNext();) {
            const auto path=i.next().captured(1);
            if (path.startsWith("generated/maps/") && (path.endsWith("/terrain.inc") || path.endsWith(".terrain.inc"))) {
                const auto json="data/maps/"+path.mid(15).chopped(3)+"json";
                if (terrainOwners.contains(json)) fail("Duplicate terrain include: "+path);
                terrainOwners.insert(json,file);
                continue;
            }
            if (path.endsWith("/layout.inc") || QDir::isAbsolutePath(path)) continue;
            auto relative=QDir::cleanPath(QFileInfo(file).path()+'/'+path);
            if (!QFileInfo::exists(root+'/'+relative)) relative=QDir::cleanPath(path);
            if (relative.startsWith("../") || !QFileInfo::exists(root+'/'+relative)) continue;
            units.insert(relative,unit);
            if (relative.startsWith("data/maps/")) {
                terrainIncludes<<relative;
                terrainOwners.insert(relative,file);
                if (input(root,relative).contains("INCBIN_U8")) files<<relative;
            } else files<<relative;
        }
        qsizetype offset=0;
        int line=1;
        for (auto it=resource.globalMatch(text);it.hasNext();) {
            const auto m=it.next();
            const auto key=m.captured(1);
            line+=QStringView(text).mid(offset,m.capturedStart()-offset).count('\n');
            offset=m.capturedStart();
            if (graphics.contains(key)) {
                const auto old=graphics.value(key);
                fail(QString("Ambiguous graphics symbol %1: %2:%3 and %4:%5")
                    .arg(key,old.source,QString::number(old.line),file,QString::number(line)));
            }
            graphics.insert(key,{file,m.captured(2),unit,line});
        }
        static const Regex palette(R"re(\b(\w+)\s*\[\]\s*(?:ALIGN\(4\)\s*)?=\s*INCBIN_U16\(\s*"([^"]+)\.gbapal"\s*\))re");
        for (auto it=tile.globalMatch(text);it.hasNext();) {
            const auto declaration=it.next().captured();
            sceneTiles+=declaration+'\n';
            if (!declaration.contains(".gbapal")) continue;
            const auto m=palette.match(declaration);
            if (m.hasMatch()) paletteSources.insert(m.captured(1),m.captured(2)+".pal");
        }
    }
    terrainIncludes.removeDuplicates();
    const QString path="data/maps/registry.json";
    if (!QFileInfo::exists(root+'/'+path)) {
        static const Regex legacy(R"re(#\s*include\s+"data/maps/([\w/-]+)/layout\.inc")re");
        for (auto it=legacy.globalMatch(layouts);it.hasNext();) {
            const auto name=it.next().captured(1);
            layoutNames<<name;
            layoutPaths.insert(name,"data/maps/"+name+"/layout.inc");
        }
        return;
    }
    registry=path;
    const auto manifest=QJsonDocument::fromJson(input(root,path)).object();
    const auto table=manifest.value("layouts").toObject();
    static const Regex relative(R"(^[A-Za-z0-9_-]+(?:/[A-Za-z0-9_-]+)*\.json\z)");
    const QString header="include/map_selection.h";
    const auto source=QString::fromLatin1(input(root,header));
    static const Regex entry(R"((?m)^\s*(MAP_DATA_[A-Z0-9_]+)\s*=\s*(0x[\da-fA-F]+|\d+)\s*,)");
    QMap<int,QString> order;
    for (auto it=entry.globalMatch(source);it.hasNext();) {
        const auto m=it.next();
        const auto key=m.captured(1);
        if (key=="MAP_DATA_COUNT") continue;
        bool ok=false;
        const auto index=m.captured(2).toInt(&ok,0);
        const auto name=key.mid(9).toLower();
        const auto file=table.value(key).toString();
        if (!ok || order.contains(index) || layoutPaths.contains(name))
            fail(header+": invalid or duplicate layout "+key);
        if (!relative.match(file).hasMatch() || file=="registry.json" || file.endsWith('\n'))
            fail(path+": missing or invalid path for "+key);
        order.insert(index,name);
        layoutPaths.insert(name,"data/maps/"+file);
    }
    if (table.isEmpty() || table.size()!=order.size() || order.lastKey()!=order.size()-1)
        fail(path+": layout IDs do not match "+header);
    layoutNames=order.values();
    QSet<QString> grids,symbols;
    for (const auto &name:layoutNames) {
        const auto file=layoutPaths.value(name);
        const auto obj=QJsonDocument::fromJson(input(root,file)).object();
        if (!obj.contains("terrain")) continue;
        if (obj.contains("terrainGrid") || obj.contains("terrainAttributes")) fail(file+": mixed terrain formats");
        const auto value=obj.value("terrain");
        if (value.isNull()) continue;
        if (!relative.match(value.toString()).hasMatch()) fail(file+": invalid terrain path");
        const auto json="data/maps/"+value.toString();
        terrainPaths.insert(name,json);
        if (terrainRecords.contains(json) && !inlineGrids.contains(json)) continue;
        const auto contents=input(root,json);
        const auto record=QJsonDocument::fromJson(contents).object();
        if (record.value("attributes").isObject()) attributeEnd(contents,json);
        const int count=attributeRows(record).size();
        if (count<1 || count>256) fail(json+": invalid attributes");
        for (QString field:{"gridSymbol","attributesSymbol"}) {
            if (terrainRecords.contains(json)) break;
            const auto key=record.value(field).toString();
            if (key.isEmpty() || symbols.contains(key)) fail(json+": missing or duplicate symbol "+key);
            symbols.insert(key);
        }
        auto addGrid=[&](QString code,QJsonValue value) {
            if (record.value("grid").isArray() || record.value("grid").isObject()) {
                const auto rows=value.toArray();
                if (rows.isEmpty() || rows.size()!=obj.value("height").toInt()) fail(json+": invalid height "+code);
                QByteArray cells;
                for (const auto &row:rows) {
                    const auto entries=row.toArray();
                    if (entries.isEmpty() || entries.size()!=obj.value("width").toInt()) fail(json+": invalid width "+code);
                    for (const auto &cell:entries) {
                        const int n=cell.toInt(-1);
                        if (n<0 || n>=count || n>255) fail(json+": invalid terrain index "+code);
                        cells.append(char(n));
                    }
                }
                inlineGrids[json].insert(code,cells);
                return;
            }
            const auto filename=value.toString();
            static const Regex binary(R"(^[A-Za-z0-9_-][A-Za-z0-9_.-]*\.bin\z)");
            if (!binary.match(filename).hasMatch()) fail(json+": invalid grid "+filename);
            const auto grid=QFileInfo(json).path()+'/'+filename;
            if (grids.contains(grid)) fail(json+": overlapping grid "+grid);
            grids.insert(grid);
            terrainGrids[json].insert(code,grid);
        };
        const auto grid=record.value("grid");
        if (grid.isObject()) {
            const auto byRegion=grid.toObject();
            if (record.contains("regionalGrids") || !byRegion.contains(region))
                fail(json+": ambiguous or missing grid for "+region);
            for (auto it=byRegion.begin();it!=byRegion.end();++it) {
                if (!Regex("^[a-z][a-z0-9_-]*$").match(it.key()).hasMatch()) fail(json+": invalid region");
                if (it.value().isArray()) addGrid(it.key(),it.value());
                else if (!it.value().isString() || !byRegion.value(it.value().toString()).isArray())
                    fail(json+": invalid grid reference "+it.key());
            }
        } else addGrid({},grid);
        const auto variants=record.value("regionalGrids");
        if (!variants.isUndefined() && !variants.isObject()) fail(json+": invalid regional grids");
        const auto entries=variants.toObject();
        for (auto it=entries.begin();it!=entries.end();++it) {
            if (!Regex("^[a-z][a-z0-9_-]*$").match(it.key()).hasMatch()) fail(json+": invalid region");
            addGrid(it.key(),it.value());
        }
        terrainRecords.insert(json,record);
    }
    if (!manifest.contains("locations")) return;
    if (!manifest.value("locations").isArray()) fail(path+": invalid locations");
    static const Regex key(R"(^MAP_[A-Z0-9_]+\z)");
    for (const auto &entry:manifest.value("locations").toArray()) {
        const auto relativePath=entry.toString();
        if (!relative.match(relativePath).hasMatch()) fail(path+": invalid location path "+relativePath);
        const auto file="data/maps/"+relativePath;
        if (file==path || layoutPaths.values().contains(file)) fail(path+": overlapping file "+file);
        const auto bytes=input(root,file);
        const auto row=QJsonDocument::fromJson(bytes).object();
        const auto map=row.value("map").toString();
        if (!key.match(map).hasMatch() || map.startsWith("MAP_DATA_") || regular.contains(map))
            fail(file+": invalid or duplicate map "+map);
        auto lookup=[&](QJsonValue value) {
            const auto id=value.toString();
            if (!table.contains(id)) fail(file+": invalid layout "+id);
            return id.mid(9).toLower();
        };
        regular.insert(map,lookup(row.value("layout")));
        if (row.contains("winter")) winter.insert(map,lookup(row.value("winter")));
        if (row.contains("levels") || row.contains("upgrade")) {
            const auto kind=row.value("upgrade").toString();
            const auto entries=row.value("levels").toObject();
            if (kind.isEmpty() || entries.isEmpty() || winter.contains(map)) fail(file+": invalid upgrade");
            upgrades.insert(map,kind);
            for (auto it=entries.begin();it!=entries.end();++it) {
                const int n=it.key().toInt();
                if (n<1 || QString::number(n)!=it.key()) fail(file+": invalid level "+it.key());
                levels[map].insert(n,lookup(it.value()));
            }
        }
        locations<<map;
        locationPaths.insert(map,file);
        locationBytes.insert(map,bytes);
    }
}

QJsonArray MapSources::attributeRows(const QJsonObject &record)
{
    const auto value=record.value("attributes");
    if (value.isArray()) return value.toArray();
    const auto obj=value.toObject();
    QJsonArray rows;
    for (int i=0;i<obj.size();++i) rows.append(obj.value(QString::number(i)));
    return rows;
}

// QJsonObject collapses duplicate keys. Inspect the original member names
// before accepting a numbered dictionary or inserting a new row.
QString MapSources::gridKey(const QString &file,const QString &region) const
{
    const auto grid=terrainRecords.value(file).value("grid");
    if (grid.isObject()) return grid.toObject().value(region).toString(region);
    return inlineGrids.value(file).contains(region)?region:QString();
}

qsizetype MapSources::attributeEnd(const QByteArray &data,const QString &file)
{
    static const Regex header(R"re("attributes"\s*:\s*\{)re");
    const auto text=QString::fromLatin1(data);
    const auto start=header.match(text);
    if (!start.hasMatch() || header.match(text,start.capturedEnd()).hasMatch())
        fail(file+": ambiguous attributes");
    QSet<int> keys;
    int depth=1;
    for (qsizetype pos=start.capturedEnd();pos<data.size();++pos) {
        const auto c=data.at(pos);
        if (c=='"') {
            const auto begin=++pos;
            while (pos<data.size() && data.at(pos)!='"') {
                if (data.at(pos)=='\\') ++pos;
                ++pos;
            }
            if (depth!=1) continue;
            const auto token=data.mid(begin,pos-begin);
            bool ok=false;
            const auto id=token.toInt(&ok);
            if (!ok || id<0 || id>255 || QByteArray::number(id)!=token)
                fail(file+": invalid attribute ID "+QString::fromLatin1(token));
            if (keys.contains(id)) fail(file+": duplicate attribute ID "+QString::number(id));
            keys.insert(id);
        } else if (c=='{' || c=='[') ++depth;
        else if ((c=='}' || c==']') && --depth==0) {
            for (int id=0;id<keys.size();++id)
                if (!keys.contains(id)) fail(file+": missing attribute ID "+QString::number(id));
            return pos;
        }
    }
    fail(file+": unterminated attributes");
}

QStringList MapSources::fields(const QString &root,const QString &name) const
{
    const auto path=layoutPaths.value(name);
    const auto bytes=input(root,path);
    if (registry.isEmpty()) {
        static const Regex separator(R"([\s{},]+)");
        auto values=active(bytes,path).split(separator,Qt::SkipEmptyParts);
        if (values.size()!=14) fail("Unexpected layout: "+path);
        return values;
    }
    const auto obj=QJsonDocument::fromJson(bytes).object();
    auto symbol=[&](const QJsonValue &value,bool nullable=false) {
        if (nullable && value.isNull()) return QString("nullptr");
        static const Regex valid("^[A-Za-z_][A-Za-z0-9_]*$");
        const auto key=value.toString();
        if (key=="nullptr" || !valid.match(key).hasMatch()) fail(path+": invalid symbol "+key);
        return key;
    };
    const auto palettes=obj.value("palettes").toArray(),layers=obj.value("layers").toArray();
    auto attrs=obj.value("terrainAttributes"),grid=obj.value("terrainGrid");
    if (obj.contains("terrain")) {
        const auto record=terrainRecords.value(terrainPaths.value(name));
        attrs=obj.value("terrain").isNull()?QJsonValue(QJsonValue::Null):record.value("attributesSymbol");
        grid=obj.value("terrain").isNull()?QJsonValue(QJsonValue::Null):record.value("gridSymbol");
    }
    const auto environment=obj.value("environment").toString();
    if (palettes.size()!=2 || layers.size()!=3 || attrs.isNull()!=grid.isNull() ||
        (environment!="MAP_ENVIRONMENT_INDOOR_RULES" && environment!="MAP_ENVIRONMENT_OUTDOOR_RULES"))
        fail("Invalid layout: "+path);
    return {symbol(obj.value("tiles")),symbol(palettes[0]),symbol(palettes[1]),
            symbol(layers[0],true),symbol(layers[1],true),symbol(layers[2],true),
            symbol(attrs,true),symbol(grid,true),QString::number(obj.value("width").toInt()),
            QString::number(obj.value("height").toInt()),environment};
}
