#include "project.h"
#include "jsonfields.h"
#include "scriptformat.h"
#include "preferences.h"

#include <QCryptographicHash>
#include <QDirIterator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <functional>
#include <stdexcept>

namespace {
[[noreturn]] void reject(const QString &message)
{
    throw std::runtime_error(message.toStdString());
}

QByteArray bytes(const QString &file)
{
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly)) reject(file);
    auto data=input.readAll();
    if (input.error()!=QFile::NoError) reject(file);
    return data;
}

// Plan all edits before writing. Refuse stale files and verify the new index
// before releasing the original bytes used for rollback.
struct Changes {
    QString root;
    QMap<QString,QByteArray> old,next;
    explicit Changes(QString root):root(root) {}
    QByteArray &edit(const QString &path)
    {
        if (!old.contains(path)) {
            if (QFileInfo(root+'/'+path).canonicalFilePath()!=root+'/'+path) reject(path);
            old[path]=next[path]=bytes(root+'/'+path);
        }
        return next[path];
    }
    void create(const QString &path,const QByteArray &data)
    {
        QFileInfo dest(root+'/'+path);
        if (dest.exists() || dest.isSymLink() || next.contains(path)) reject("Already exists: "+path);
        next[path]=data;
    }
    void write(const QString &path,const QByteArray &data)
    {
        QSaveFile out(root+'/'+path);
        if (!out.open(QIODevice::WriteOnly) || out.write(data)!=data.size() || !out.commit())
            reject(path+": "+out.errorString());
    }
    void apply(Project &project,const QString &target,const std::function<void(const Project&)> &verify={})
    {
        QStringList written;
        // Keep a recovery copy until all linked layouts have been read back.
        QTemporaryFile recovery;
        if (verify) {
            const auto dir=QFileInfo(editorSettings().fileName()).absolutePath()+"/tmp";
            if (!QDir().mkpath(dir)) reject(dir);
            recovery.setFileTemplate(dir+"/resize-XXXXXX.json");
            QJsonObject files;
            for (auto it=old.cbegin();it!=old.cend();++it)
                files.insert(it.key(),QString::fromLatin1(it.value().toBase64()));
            const auto data=QJsonDocument(QJsonObject{{"project",root},{"files",files}}).toJson();
            if (!recovery.open() || recovery.write(data)!=data.size() || !recovery.flush())
                reject(dir+": "+recovery.errorString());
            recovery.close();
            if (bytes(recovery.fileName())!=data) reject(recovery.fileName());
        }
        try {
            for (const auto &path:next.keys()) {
                const QString file=root+'/'+path;
                if (old.contains(path)) {
                    if (QFileInfo(file).canonicalFilePath()!=file || bytes(file)!=old[path]) reject("Changed: "+path);
                    write(path,next[path]);
                    written.prepend(path);
                } else {
                    const auto parent=QFileInfo(file).absolutePath();
                    if (QFileInfo(parent).canonicalFilePath()!=parent) reject(parent);
                    QFile out(file);
                    if (!out.open(QIODevice::NewOnly|QIODevice::WriteOnly)) reject(file);
                    written.prepend(path);
                    if (out.write(next[path])!=next[path].size() || !out.flush()) reject(file);
                }
                if (bytes(file)!=next[path]) reject(file);
            }
            Project result;
            result.open(root,project.region,project.localization);
            result.load(target);
            if (verify) verify(result);
            project=std::move(result);
        } catch (...) {
            QStringList failed;
            for (const auto &path:written) {
                try {
                    if (old.contains(path)) write(path,old[path]);
                    else if (!QFile::remove(root+'/'+path)) failed<<path;
                } catch (...) { failed<<path; }
            }
            if (!failed.isEmpty()) {
                if (verify) recovery.setAutoRemove(false);
                reject("Rollback failed: "+failed.join(", ")+(verify?"\n"+recovery.fileName():QString()));
            }
            throw;
        }
    }
};

QByteArray newline(const QByteArray &data) { return data.contains("\r\n")?"\r\n":"\n"; }

// JSON object iteration in Qt sorts keys alphabetically. Keep the game's
// registry ordered by enum number so an append doesn't rewrite every row.
QByteArray layoutRegistry(QJsonObject index,const QStringList &names,const QByteArray &previous)
{
    const auto entries=index.value("layouts").toObject();
    if (entries.size()!=names.size()) reject("Layout registry changed");
    QByteArray rows;
    for (const auto &name:names) {
        const auto key="MAP_DATA_"+name.toUpper();
        const auto value=entries.value(key);
        if (!value.isString()) reject(key);
        auto row=QJsonDocument(QJsonObject{{key,value}}).toJson(QJsonDocument::Compact);
        if (!rows.isEmpty()) rows+=",\n";
        rows+="        "+row.mid(1,row.size()-2).replace("\":\"","\": \"");
    }
    if (index.size()!=1) {
        const auto start=previous.indexOf("\"layouts\"");
        const auto begin=previous.indexOf('{',start);
        const auto end=previous.indexOf('}',begin);
        if (start>=0 && begin>=0 && end>begin) {
            auto updated=previous;
            updated.replace(begin+1,end-begin-1,QByteArray("\n"+rows+"\n    ").replace("\n",newline(previous)));
            if (QJsonDocument::fromJson(updated).object()==index) return updated;
        }
        return QJsonDocument(index).toJson();
    }
    QByteArray result="{\n    \"layouts\": {\n"+rows+"\n    }\n}\n";
    return result.replace("\n",newline(previous));
}

QStringList references(const QString &root,const QRegularExpression &pattern,const QStringList &skip)
{
    QStringList result;
    for (QString dir:{"src","include","data","text"}) {
        QDirIterator files(root+'/'+dir,{"*.c","*.cc","*.h","*.hh","*.inc","*.cpp","*.s","*.json"},QDir::Files,QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const auto file=files.next();
            if (skip.contains(file.mid(root.size()+1)) || QFileInfo(file).isSymLink()) continue;
            const auto body=QString::fromUtf8(bytes(file));
            auto m=pattern.match(body);
            if (m.hasMatch()) result<<file.mid(root.size()+1)+":"+QString::number(1+body.left(m.capturedStart()).count('\n'));
        }
    }
    return result;
}

}

void Project::flipSceneCell(QString placement,QString symbol,int z,QPoint cell,bool horizontal,bool vertical)
{
    if (placement.isEmpty() || z<0 || z>2) reject("Invalid scene layer");
    for (const auto &patch:fixedScenes.value(map.name)) {
        if (patch.placement!=placement || patch.symbol!=symbol) continue;
        const auto path=patch.layerFiles[z];
        if (path.isEmpty() || !QRect(QPoint(),patch.area.size()).contains(cell)) reject("Invalid scene cell");
        const int index=cell.y()*patch.area.width()+cell.x();
        const quint16 mask=(horizontal?0x400:0)|(vertical?0x800:0);
        if (!mask) return;
        const quint16 expected=patch.layers[z].at(index)^mask;
        Changes edits(root);
        auto &raw=edits.edit(path);
        if (raw.size()!=patch.layers[z].size()*2) reject(path);
        for (int i=0;i<patch.layers[z].size();++i)
            if ((uchar(raw.at(i*2))|(uchar(raw.at(i*2+1))<<8))!=patch.layers[z].at(i)) reject("Changed on disk: "+path);
        raw[index*2+1]=char(expected>>8);
        const auto name=map.name;
        edits.apply(*this,name,[&](const Project &updated){
            for (const auto &p:updated.fixedScenes.value(name))
                if (p.placement==placement && p.symbol==symbol && p.area==patch.area &&
                    p.layerFiles[z]==path && p.layers[z].value(index)==expected) return;
            reject("Scene changed: "+placement);
        });
        return;
    }
    reject("Unknown scene: "+placement);
}

void Project::editFishing(int id,QString area,QRect bounds)
{
    auto row=fishing.value(id);
    if (row.file.isEmpty() || !fishingAreas.contains(area) || !bounds.isValid() ||
        row.map!=locationForLayout(map.name) || !QRect(0,0,map.width,map.height).contains(bounds))
        reject("Invalid fishing rectangle");
    Changes edits(root);
    auto &raw=edits.edit(row.file);
    if (raw!=row.original || mapSources.locationBytes.value(row.map)!=bytes(root+'/'+mapSources.locationPaths.value(row.map)))
        reject("Changed on disk: "+row.file);
    const auto text=QString::fromUtf8(raw);
    const auto match=QRegularExpression("\""+QString::number(id)+R"("\s*:\s*\{([^{}]+)\})").match(text);
    if (!match.hasMatch()) reject(row.file);
    auto body=match.captured(1);
    body.replace("\""+row.area+"\"","\""+area+"\"");
    if (bounds!=row.bounds) body.replace(QRegularExpression(R"(\[[^\]]+\])"),
        QString("[%1, %2, %3, %4]").arg(bounds.left()).arg(bounds.top()).arg(bounds.right()).arg(bounds.bottom()));
    raw=QString(text).replace(match.capturedStart(1),match.capturedLength(1),body).toUtf8();
    edits.apply(*this,map.name,[&](const Project &next){
        const auto result=next.fishing.value(id);
        if (result.bounds!=bounds || result.area!=area || result.map!=row.map) reject(row.file);
    });
}

void Project::moveScene(const QString &id,QPoint origin)
{
    const auto file=placementFiles.value(id);
    if (file.isEmpty() || origin.x()>255 || origin.y()>255) reject("Invalid scene: "+id);
    bool found=false;
    for (const auto &p:fixedScenes.value(map.name)) {
        if (p.placement!=id) continue;
        if (!QRect(0,0,map.width,map.height).contains(QRect(origin,p.area.size()))) reject("Outside layout: "+id);
        found=true;
    }
    if (!found) reject("Different layout: "+id);
    Changes edits(root);
    auto &raw=edits.edit(file);
    if (raw!=sceneBytes.value(file)) reject("Scene changed. Rescan: "+file);
    auto doc=QJsonDocument::fromJson(raw).object();
    auto rows=doc.value("placements").toArray();
    static const QRegularExpression pair(R"("originTiles"\s*:\s*\[\s*(\d+)\s*,\s*(\d+)\s*\])");
    const auto text=QString::fromLatin1(raw);
    auto matches=pair.globalMatch(text);
    for (int i=0;i<rows.size();++i) {
        if (!matches.hasNext()) reject(file);
        auto m=matches.next();
        auto row=rows.at(i).toObject();
        if (row.value("id").toString()!=id) continue;
        row.insert("originTiles",QJsonArray{origin.x(),origin.y()});
        rows.replace(i,row);
        raw.replace(m.capturedStart(2),m.capturedLength(2),QByteArray::number(origin.y()));
        raw.replace(m.capturedStart(1),m.capturedLength(1),QByteArray::number(origin.x()));
        break;
    }
    doc.insert("placements",rows);
    if (QJsonDocument::fromJson(raw).object()!=doc) reject("Ambiguous placement: "+file);
    const auto name=map.name;
    edits.apply(*this,name,[&](const Project &updated){
        for (const auto &p:updated.fixedScenes.value(name))
            if (p.placement==id && p.area.topLeft()==origin) return;
        reject(file);
    });
}

void Project::moveDoor(const QString &id,QPoint origin)
{
    const auto d=doors.value(id);
    if (d.file.isEmpty() || (d.layout!=map.name && d.winterLayout!=map.name) || origin.x()>255 || origin.y()>255 ||
        !QRect(0,0,map.width,map.height).contains(QRect(origin,d.area.size())))
        reject("Invalid door placement: "+id);
    for (const auto &name:{d.layout,d.winterLayout}) {
        if (name.isEmpty()) continue;
        const auto &layout=definitions.constFind(name)->layout;
        if (!QRect(0,0,layout.width,layout.height).contains(QRect(origin,d.area.size()))) reject(name);
    }
    Changes changes(root);
    auto &raw=changes.edit(d.file);
    if (raw!=d.original) reject("Door changed. Rescan before saving: "+d.file);
    // Preserve formatting, extension fields and the independently authored return script.
    static const QRegularExpression coords(R"("originTiles"\s*:\s*\[\s*(\d+)\s*,\s*(\d+)\s*\])");
    const auto body=QString::fromLatin1(raw);
    const auto m=coords.match(body);
    if (!m.hasMatch() || coords.match(body,m.capturedEnd()).hasMatch()) reject(d.file);
    raw.replace(m.capturedStart(2),m.capturedLength(2),QByteArray::number(origin.y()));
    raw.replace(m.capturedStart(1),m.capturedLength(1),QByteArray::number(origin.x()));
    const auto target=map.name;
    changes.apply(*this,target,[&](const Project &result){
        if (!result.doors.contains(d.id) || result.doors.value(d.id).area.topLeft()!=origin) reject(d.file);
    });
}

QString Project::eventBody(const Warp &warp) const
{
    const ScriptFormat format(root);
    if (warp.map.isEmpty()) return format.modern ?
        "    OpenTalkWindow();\n    ShowTalkMessage(%1);\n    CloseTalkWindow();\n" :
        "    TalkOpen();\n    TalkMessage(%1);\n    TalkClose();\n";
    if (!QStringList{"FACING_DOWN","FACING_UP","FACING_LEFT","FACING_RIGHT"}.contains(warp.facing) ||
        !QRegularExpression("^MAP_[A-Z0-9_]+$").match(warp.map).hasMatch() || layoutForMap(warp.map).isEmpty())
        reject("Unknown destination");
    const auto xy=QString("X(%1), Y(%2)").arg(warp.position.x()).arg(warp.position.y());
    QString result;
    if (warp.door) result+=format.modern ? "    PlaySoundSequence(AUDIO_START, AUDIO_SFX_OPEN_DOOR);\n" :
                                         "    PlaySong(AUDIO_START, AUDIO_SFX_OPEN_DOOR);\n";
    result+="    FadeOutScreen(SCREEN_FADE_STYLE_BLACK_MOSAIC, SCREEN_FADE_SPEED_NORMAL);\n";
    result+="    ChangeMap("+warp.map+", "+xy+");\n";
    result+="    SetEntityPosition(ENTITY_PLAYER, "+xy+", "+warp.facing+");\n";
    if (warp.horse) result+="    if (IsPlayerRidingHorse() == TRUE)\n    {\n"
        "        SetEntityPosition(ENTITY_FARM_HORSE, "+xy+", "+warp.facing+");\n    }\n";
    return result+"    FadeInScreen(SCREEN_FADE_STYLE_BLACK_MOSAIC, SCREEN_FADE_SPEED_NORMAL);\n";
}

QString Project::newEvent(const QString &label,const Warp &warp)
{
    if (label=="FomtmapUnused" || !QRegularExpression("^[a-zA-Z][a-zA-Z0-9_]{0,47}$").match(label).hasMatch())
        reject("Invalid event name: "+label);
    Changes changes(root);
    const ScriptFormat format(root);
    const auto tableFile=format.table;
    auto &table=changes.edit(tableFile);
    auto end=table.lastIndexOf("};");
    if (end<0) reject(tableFile);
    const auto body=QString::fromUtf8(table.left(end));
    const QRegularExpression entry(R"(/\*\s*0x([0-9A-Fa-f]+)\s*\*/\s*EventScript_(\d+)\w*\s*,)");
    int id=1;
    qsizetype last=0;
    for (auto it=entry.globalMatch(body);it.hasNext();) {
        const auto match=it.next();
        if (match.captured(1).toInt(nullptr,16)!=id || match.captured(2).toInt()!=id ||
            (last && !body.mid(last,match.capturedStart()-last).trimmed().isEmpty())) reject(tableFile);
        last=match.capturedEnd();
        ++id;
    }
    if (!last || !body.mid(last).trimmed().isEmpty() || id>=65535) reject(tableFile);
    const auto symbol=QString("EventScript_%1_%2").arg(id,4,10,QChar('0')).arg(label);
    const auto text="gText_"+symbol.mid(12);
    table.insert(end,"    /* 0x"+QByteArray::number(id,16).toUpper().rightJustified(4,'0')+
                 " */ "+symbol.toLatin1()+","+newline(table));
    const auto header=symbol+format.header;
    if (!warp.map.isEmpty()) {
        Project destination=*this;
        destination.load(layoutForMap(warp.map));
        if (!QRect(0,0,destination.map.width*8,destination.map.height*8).contains(warp.position) ||
            !QRegularExpression("\\b"+warp.map+"\\s*=").match(QString::fromUtf8(bytes(ScriptFormat::constants(root,"maps")))).hasMatch())
            reject("Invalid target");
    } else for (const auto &region:localizations) {
        if (!QFileInfo(root+"/text/"+region+"/script").isDir()) continue;
        auto content=QString(format.modern ? "const char %1[] =\n    \"...{Press}\";\n" :
            "mary_text_table\n{\n    const char %1[] =\n        \"...{Press}\";\n};\n").arg(text);
        changes.create("text/"+region+"/script/"+header,content.toUtf8());
    }
    QString script;
    for (const auto &name:format.headers())
        script+="#include \""+name+"\"\n";
    if (warp.map.isEmpty()) script+="#include \""+header+"\"\n";
    script+="\nvoid "+symbol+"(void)\n{\n"+eventBody(warp).replace("%1",text)+"}\n";
    changes.create("data/scripts/"+symbol+format.source,script.toUtf8());
    changes.apply(*this,map.name);
    return symbol;
}

void Project::removeEvent(const QString &symbol)
{
    const auto match=QRegularExpression(R"(^EventScript_(\d+)(?:_\w+)?$)").match(symbol);
    const auto path=sources.value(symbol);
    const ScriptFormat format(root);
    const auto tableFile=format.table;
    if (!match.hasMatch() || path!="data/scripts/"+symbol+format.source || sources.values().count(path)!=1)
        reject("Expected one event per file: "+symbol);
    Changes changes(root);
    auto &table=changes.edit(tableFile);
    const auto token=symbol.toLatin1()+",";
    if (table.count(token)!=1) reject(tableFile);
    auto &script=changes.edit(path);
    const QString reserved="EventScript_"+match.captured(1)+"_FomtmapUnused";
    if (sources.contains(reserved)) reject(reserved);
    const QRegularExpression ref("\\b"+symbol+"\\b");
    auto refs=references(root,ref,{tableFile,path});
    // A removed cell can leave an unused attribute in the dictionary. Keep
    // attribute numbers stable, clearing only slots unused in every region.
    const auto sites=refs;
    for (const auto &site:sites) {
        auto file=site.section(':',0,0);
        if (!file.startsWith("data/maps/") || (!file.endsWith(".inc") && !mapSources.terrainRecords.contains(file))) continue;
        bool found=false;
        for (const auto &name:names) {
            if (definitions.value(name).layout.terrain!=file) continue;
            for (const auto &region:regions) {
                Project check=currentMaps(region);
                check.load(name);
                for (int n:check.map.grid) {
                    auto a=check.map.attributes.at(n);
                    if (a.step==symbol || a.interact==symbol) reject("Still bound: "+name+" / "+region);
                }
            }
            found=true;
        }
        if (!found) continue;
        auto &terrain=changes.edit(file);
        if (mapSources.terrainRecords.contains(file)) {
            auto obj=QJsonDocument::fromJson(terrain).object();
            auto attrs=MapSources::attributeRows(obj);
            for (int i=0;i<attrs.size();++i) {
                auto entry=attrs.at(i).toObject();
                for (QString field:{"step","interact"})
                    if (entry.value(field).toString()==symbol) entry.insert(field,QJsonValue::Null);
                attrs.replace(i,entry);
            }
            if (obj.value("attributes").isObject()) {
                QJsonObject numbered;
                for (int i=0;i<attrs.size();++i) numbered.insert(QString::number(i),attrs.at(i));
                obj.insert("attributes",numbered);
            } else obj.insert("attributes",attrs);
            auto updated=QString::fromUtf8(terrain);
            updated.replace(QRegularExpression("\""+QRegularExpression::escape(symbol)+"\""),"null");
            if (QJsonDocument::fromJson(updated.toUtf8()).object()!=obj) reject("Ambiguous event: "+file);
            terrain=updated.toUtf8();
            if (!terrain.contains(symbol.toLatin1())) refs.removeAll(site);
            continue;
        }
        auto data=QString::fromLatin1(terrain);
        if (data.count("FieldRenderTileAttributes const ")!=1 || data.contains('#')) continue;
        data.replace(ref,"0x0000");
        terrain=data.toLatin1();
        refs.removeAll(site);
    }
    if (!refs.isEmpty()) reject("Referenced by:\n"+refs.join('\n'));
    changes.create(path+".disabled",script);
    script="void "+reserved.toLatin1()+"(void)\n{\n}\n";
    table.replace(token,reserved.toLatin1()+",");
    changes.apply(*this,map.name);
}

namespace {
const QString enumFile="include/map_selection.h", rulesFile="graphics_file_rules.mk";
QByteArray checksum(const QByteArray &block)
{
    return QCryptographicHash::hash(block,QCryptographicHash::Sha256).toHex();
}
QByteArray marker(const QString &name,bool make)
{
    return (make?"# ":"// ")+QByteArray("fomtmap ")+name.toLatin1()+" ";
}
QString registrationKey(const QString &root,const QString &name)
{
    return "registrations/"+checksum((root+'\n'+name).toUtf8());
}

QByteArray symbolStem(const QString &name)
{
    QByteArray stem="gMap";
    for (auto part:name.split('_')) {
        part[0]=part[0].toUpper();
        stem+=part.toLatin1();
    }
    return stem;
}

QString registrationHash(QByteArray line)
{
    // Width changes after a legitimate resize. Hash the rest of the line.
    if (line.endsWith('\r')) line.chop(1);
    if (line.startsWith("extern u8 const ") && line.contains("TerrainGrid[][")) {
        static const QRegularExpression width(R"(\[\d+\];$)");
        line=QString::fromLatin1(line).replace(width,"[];").toLatin1();
    }
    return QString::fromLatin1(checksum(line));
}

void insert(QByteArray &file,QStringList &receipt,const QByteArray &where,QByteArray body)
{
    const auto pos=where.isEmpty()?file.size():file.indexOf(where);
    if (where.isEmpty() && !file.endsWith('\n')) reject("Expected a final newline before registration");
    if (pos<0 || (!where.isEmpty() && file.count(where)!=1)) reject("Missing or ambiguous: "+where);
    body.replace("\r\n","\n");
    for (const auto &line:body.split('\n'))
        if (!line.isEmpty()) receipt<<registrationHash(line);
    file.insert(pos,body.replace("\n",newline(file)));
}
}

QStringList Project::extensionGroup() const
{
    if (map.name.isEmpty()) return {};
    QStringList group{map.name};
    for (int i=0;i<group.size();++i) {
        const auto &layout=definitions.constFind(group[i])->layout;
        for (const auto &file:layout.layers+QStringList{layout.terrain})
            for (const auto &user:users(file))
                if (!group.contains(user)) group.append(user);
    }
    return group;
}

QString Project::extensionIssue(int width,int height) const
{
    for (const auto &name:extensionGroup()) {
        const auto &layout=definitions.constFind(name)->layout;
        if (name=="farm" || name=="farm_winter") return "Farm terrain is fixed at 128 × 88 in the game.";
        if (layout.terrain.isEmpty()) return "This map has no editable terrain grid.";
        if (layout.width!=map.width || layout.height!=map.height) return "Shared layouts have different sizes.";
    }
    if (width<map.width || height<map.height || (width==map.width && height==map.height))
        return "Increase width or height.";
    // The 240x160 viewport copies 31 cells over 21 lines, including one
    // extra row and column at the camera's bottom-right limit.
    if (qint64(width)*(qint64(height)+1)+1>mapCapacity) return "Not enough space in the 15,488-tile buffer including viewport margins.";
    return {};
}

namespace {
void changeGridDeclaration(QByteArray &data,const QString &name,const QString &grid,int oldWidth,int width)
{
    const QRegularExpression declaration(R"(\bextern\s+u8\s+const\s+)"+grid+R"(\s*\[\]\[(\d+)\]\s*;)");
    auto it=declaration.globalMatch(QString::fromLatin1(data));
    if (!it.hasNext()) reject("Missing terrain declaration: "+grid);
    auto m=it.next();
    if (it.hasNext() || m.captured(1).toInt()!=oldWidth) reject("Unexpected terrain declaration: "+grid);
    // Duplicated layouts keep checksummed declaration blocks in both C++ files.
    const auto mark=marker(name,false);
    const auto start=data.lastIndexOf(mark,m.capturedStart());
    const auto begin=data.indexOf('\n',start)+1;
    const auto end=data.indexOf(mark+"end",begin);
    if (start>=0 && (begin<=0 || end<m.capturedEnd() ||
        checksum(data.mid(begin,end-begin).replace("\r\n","\n"))!=data.mid(start+mark.size(),64)))
        reject("Modified registration: "+name);
    data.replace(m.capturedStart(1),m.capturedLength(1),QByteArray::number(width));
    if (start>=0) {
        const auto body=data.mid(begin,data.indexOf(mark+"end",begin)-begin);
        data.replace(start+mark.size(),64,checksum(QByteArray(body).replace("\r\n","\n")));
    }
}

void growGrid(QByteArray &data,const QString &symbol,int oldWidth,int oldHeight,int width,int height,int fill)
{
    const auto text=QString::fromLatin1(data);
    const QRegularExpression grid(R"(\bu8\s+const\s+)"+symbol+
        R"(\s*\[\]\[(\d+)\]\s*ALIGN\(4\)\s*=\s*\{([^;]+?)\}\s*;)");
    const QRegularExpression row(R"(\{\s*\d+(?:\s*,\s*\d+)*\s*\})");
    const auto value=QByteArray::number(fill);
    const auto extra=(", "+value).repeated(width-oldWidth);
    const auto newRow="    { "+value+(", "+value).repeated(width-1)+" },"+newline(data);
    // Edit all regional definitions in reverse byte order. Keep the attribute
    // dictionary and existing cell text, including each region's distinct rows.
    QList<QRegularExpressionMatch> matches;
    for (auto it=grid.globalMatch(text);it.hasNext();) matches.prepend(it.next());
    if (matches.isEmpty()) reject(symbol);
    for (const auto &m:matches) {
        auto body=m.captured(2);
        if (m.captured(1).toInt()!=oldWidth || body.contains(QRegularExpression(R"([^\s{},0-9])")))
            reject("Unexpected terrain format: "+symbol);
        QList<int> ends;
        for (auto it=row.globalMatch(body);it.hasNext();) {
            auto line=it.next();
            if (line.captured().count(',')!=oldWidth-1) reject(symbol);
            int pos=line.capturedEnd()-1;
            while (body[pos-1].isSpace()) --pos;
            ends.prepend(pos);
        }
        if (ends.size()!=oldHeight) reject(symbol);
        if (height>oldHeight) {
            if (!body.trimmed().endsWith(',')) body.insert(body.lastIndexOf('}')+1,',');
            if (!body.endsWith('\n')) body+=QString::fromLatin1(newline(data));
            body+=QString::fromLatin1(newRow.repeated(height-oldHeight));
        }
        for (int pos:ends) body.insert(pos,QString::fromLatin1(extra));
        data.replace(m.capturedStart(2),m.capturedLength(2),body.toLatin1());
        data.replace(m.capturedStart(1),m.capturedLength(1),QByteArray::number(width));
    }
}
}

namespace {
// Git stores exact byte images. Never stage, stash or check out project files:
// clean filters and autocrlf would otherwise change uncommitted work.
QByteArray gitCommand(const QString &root,QStringList args,const QByteArray &input={})
{
    const auto git=QStandardPaths::findExecutable("git");
    if (git.isEmpty()) reject("Git unavailable");
    QProcess proc;
    auto env=QProcessEnvironment::systemEnvironment();
    for (const auto &key:env.keys())
        if (key.startsWith("GIT_")) env.remove(key);
    env.insert("GIT_TERMINAL_PROMPT","0");
    proc.setProcessEnvironment(env);
    proc.setWorkingDirectory(root);
    args.prepend("--no-replace-objects");
    proc.start(git,args);
    if (!proc.waitForStarted(5000)) reject("Git unavailable");
    if (!input.isEmpty() && proc.write(input)!=input.size()) reject("Git backup failed");
    proc.closeWriteChannel();
    if (!proc.waitForFinished(20000) || proc.exitStatus()!=QProcess::NormalExit || proc.exitCode()!=0)
        reject("Git: "+QString::fromUtf8(proc.readAllStandardError()).trimmed());
    return proc.readAllStandardOutput();
}

QString historyKey(const Project &p)
{
    auto names=p.extensionGroup();
    names.sort();
    return "expansion/"+checksum((p.root+'\n'+names.join('\n')).toUtf8());
}

QString dimension(int w,int h) { return QString::number(w)+"x"+QString::number(h); }

QString gitContext(const Project &p)
{
    // symbolic-ref also works for a new repository with no commits yet.
    QByteArray head;
    try { head=gitCommand(p.root,{"symbolic-ref","--quiet","HEAD"}); }
    catch (const std::exception &) { head=gitCommand(p.root,{"rev-parse","--verify","HEAD"}); }
    return QString::fromLatin1(checksum(gitCommand(p.root,{"rev-parse","--absolute-git-dir"})+head));
}

QString backupRef(const QString &object)
{
    static const QRegularExpression oid("^(?:[0-9a-f]{40}|[0-9a-f]{64})$");
    if (!oid.match(object).hasMatch()) reject("Invalid Git backup");
    return "refs/fomtmap/expansions/"+object;
}

struct ExpansionHistory {
    QString key;
    QByteArray original;
    QJsonArray records;
    int cursor;
    explicit ExpansionHistory(const Project &p):key(historyKey(p))
    {
        original=editorSettings().value(key).toByteArray();
        const auto json=QJsonDocument::fromJson(original).object();
        records=json["records"].toArray();
        cursor=json["cursor"].toInt();
    }
    QJsonObject record(bool redo) const
    {
        const int index=redo?cursor:cursor-1;
        return index>=0 && index<records.size()?records.at(index).toObject():QJsonObject();
    }
    void save() const
    {
        auto settings=editorSettings();
        settings.sync();
        if (settings.value(key).toByteArray()!=original) reject("Expansion history changed");
        const auto bytes=QJsonDocument(QJsonObject{{"records",records},{"cursor",cursor}}).toJson(QJsonDocument::Compact);
        settings.setValue(key,bytes);
        settings.sync();
        if (settings.status()!=QSettings::NoError) {
            settings.setValue(key,original);
            reject("Cannot save expansion history");
        }
    }
    void snapshot(const Project &p,const Changes &edits,int width,int height)
    {
        QJsonObject files;
        for (auto it=edits.old.cbegin();it!=edits.old.cend();++it) {
            const auto after=edits.next.value(it.key());
            if (after==it.value()) continue;
            files.insert(it.key(),QJsonArray{QString::fromLatin1(it.value().toBase64()),
                                             QString::fromLatin1(after.toBase64())});
        }
        const auto data=QJsonDocument(files).toJson(QJsonDocument::Compact);
        const auto object=QString::fromLatin1(gitCommand(p.root,{"hash-object","-w","--stdin"},data).trimmed());
        const auto ref=backupRef(object);
        gitCommand(p.root,{"update-ref","--no-deref",ref,object});
        if (gitCommand(p.root,{"cat-file","blob",ref})!=data) reject("Git backup failed");
        if (cursor<0 || cursor>records.size()) reject("Invalid expansion history");
        while (records.size()>cursor) records.removeLast();
        records.append(QJsonObject{{"object",object},{"sha256",QString::fromLatin1(checksum(data))},
            {"context",gitContext(p)},{"before",dimension(p.map.width,p.map.height)},{"after",dimension(width,height)}});
        ++cursor;
    }
};
}

bool Project::hasExtensionGit() const
{
    if (root.isEmpty()) return false;
    try { return gitCommand(root,{"rev-parse","--is-inside-work-tree"}).trimmed()=="true"; }
    catch (const std::exception &) { return false; }
}

QSize Project::extensionTarget(bool redo) const
{
    if (map.name.isEmpty()) return {};
    const auto entry=ExpansionHistory(*this).record(redo);
    if (entry[redo?"before":"after"].toString()!=dimension(map.width,map.height)) return {};
    const auto size=entry[redo?"after":"before"].toString().split('x');
    return {size.value(0).toInt(),size.value(1).toInt()};
}

void Project::restoreExtension(bool redo)
{
    const auto target=extensionTarget(redo);
    if (target.isEmpty() || !hasExtensionGit()) reject("Git backup unavailable");
    ExpansionHistory history(*this);
    const auto record=history.record(redo);
    if (record["context"].toString()!=gitContext(*this)) reject("Git branch changed");
    const auto object=record["object"].toString();
    const auto data=gitCommand(root,{"cat-file","blob",backupRef(object)});
    if (QString::fromLatin1(checksum(data))!=record["sha256"].toString()) reject("Git backup mismatch");
    const auto files=QJsonDocument::fromJson(data).object();
    if (files.isEmpty()) reject("Invalid Git backup");
    Changes edits(root);
    const auto group=extensionGroup();
    QSet<QString> allowed{mapSources.layoutFile,"include/map_terrain.hh"};
    for (const auto &name:group) {
        const auto &layout=definitions.constFind(name)->layout;
        allowed.insert(mapSources.layoutPaths.value(name));
        allowed.insert(layout.terrain);
        for (const auto &file:mapSources.terrainGrids.value(layout.terrain)) allowed.insert(file);
        allowed.insert(mapSources.terrainOwners.value(layout.terrain));
        for (const auto &layer:layout.layers) allowed.insert(layer);
    }
    QStringList conflicts;
    for (auto it=files.begin();it!=files.end();++it) {
        const auto path=it.key();
        const auto pair=it.value().toArray();
        if (!allowed.contains(path) || pair.size()!=2) reject("Invalid Git backup");
        auto &dest=edits.edit(path);
        if (dest!=QByteArray::fromBase64(pair.at(redo?0:1).toString().toLatin1())) conflicts<<path;
        dest=QByteArray::fromBase64(pair.at(redo?1:0).toString().toLatin1());
    }
    if (!conflicts.isEmpty()) reject("Changed on disk:\n"+conflicts.join('\n'));
    const QString current=map.name;
    Project disk;
    disk.open(root,region,localization);
    disk.load(current);
    if (disk.extensionGroup()!=group) reject("Linked layouts changed");
    edits.apply(*this,current,[&](const Project &result){
        Project check=result;
        for (const auto &name:group) {
            check.load(name);
            if (QSize(check.map.width,check.map.height)!=target) reject("Restored size mismatch");
        }
        history.cursor+=redo?1:-1;
        history.save();
    });
}

// Replace exactly one numeric array. The descriptor and other regions keep
// their original byte order, indentation and line endings.
static void writeGrid(QByteArray &data,QString code,const QByteArray &cells,int width)
{
    const auto key=code.isEmpty()?QString("grid"):code;
    const auto text=QString::fromLatin1(data);
    const auto match=QRegularExpression("\""+QRegularExpression::escape(key)+"\"\\s*:\\s*\\[").match(text);
    if (!match.hasMatch() || width<=0 || cells.isEmpty() || cells.size()%width) reject("Invalid grid: "+key);
    const auto start=match.capturedEnd()-1;
    qsizetype end=start+1;
    int depth=1;
    while (end<data.size() && depth>0) {
        const auto c=data.at(end++);
        if (c=='[') ++depth;
        if (c==']') --depth;
    }
    if (depth) reject("Unclosed grid: "+key);
    int maximum=0;
    for (unsigned char c:cells) maximum=qMax(maximum,int(c));
    const int digits=QByteArray::number(maximum).size();
    const auto nl=newline(data);
    const QByteArray indent(code.isEmpty()?4:8,' ');
    QByteArray body="[";
    for (int i=0;i<cells.size();++i) {
        if (i%width==0) {
            if (i) body+="],";
            body+=nl+indent+"    [";
        } else body+=", ";
        body+=QByteArray::number(uchar(cells.at(i))).rightJustified(digits);
    }
    body+="]"+nl+indent+"]";
    data.replace(start,end-start,body);
}

static QByteArray terrainRow(const Terrain &t,bool numbered,QString key)
{
    auto script=[](QString s)->QByteArray{return s.isEmpty()?QByteArray("null"):"\""+s.toLatin1()+"\"";};
    QByteArray row="\n        ";
    if (numbered) row+="\""+key.toLatin1()+"\": ";
    row+="{\n            \"blocksMovement\": ";
    row+=t.blocked?"true":"false";
    row+=",\n            \"water\": ";
    row+=t.water?"true":"false";
    row+=",\n            \"step\": "+script(t.step)+",\n            \"interact\": "+script(t.interact)+"\n        }";
    return row;
}

static void appendTerrain(QByteArray &data,const Terrain &t)
{
    auto obj=QJsonDocument::fromJson(data).object();
    auto rows=MapSources::attributeRows(obj);
    const bool numbered=obj.value("attributes").isObject();
    const auto key=QString::number(rows.size());
    auto event=[](QString s){return s.isEmpty()?QJsonValue(QJsonValue::Null):QJsonValue(s);};
    rows.append(QJsonObject{{"blocksMovement",t.blocked},{"water",t.water},
                            {"step",event(t.step)},{"interact",event(t.interact)}});
    if (numbered) {
        auto table=obj.value("attributes").toObject();
        table.insert(key,rows.last());
        obj.insert("attributes",table);
    } else obj.insert("attributes",rows);
    const auto start=data.indexOf("\"attributes\"");
    const auto end=numbered?MapSources::attributeEnd(data,"terrain"):data.indexOf(']',start);
    const auto last=data.lastIndexOf('}',end-1);
    if (start<0 || last<=start || end<=last) reject("Invalid attributes");
    auto row=","+terrainRow(t,numbered,key);
    data.insert(last+1,row.replace("\n",newline(data)));
    if (QJsonDocument::fromJson(data).object()!=obj) reject("Invalid terrain attribute");
}

void Project::setSceneTerrain(QString placement,QString symbol,QPoint cell,Terrain value)
{
    for (const auto &s:{value.step,value.interact})
        if (!s.isEmpty() && !sources.contains(s)) reject("Unknown event: "+s);
    for (const auto &p:fixedScenes.value(map.name)) {
        if (p.placement!=placement || p.symbol!=symbol) continue;
        const auto path=p.terrainFile;
        if (path.isEmpty() || !QRect(QPoint(),p.area.size()).contains(cell)) reject("Invalid scene terrain cell");
        auto matches=[&](const Terrain &a){
            return a.blocked==value.blocked && a.water==value.water && a.step==value.step && a.interact==value.interact;
        };
        const int width=p.area.width(),i=cell.y()*width+cell.x();
        if (matches(p.dictionary.at(p.grid.at(i)))) return;
        const int index=std::find_if(p.dictionary.begin(),p.dictionary.end(),matches)-p.dictionary.begin();
        if (index>=256) reject("Scene terrain table full");
        Changes edits(root);
        auto &raw=edits.edit(path);
        if (raw!=sceneTerrainBytes.value(path)) reject("Changed on disk: "+path);
        // Keep the full source grid even when editing a shorter winter view.
        QByteArray cells;
        for (const auto &row:QJsonDocument::fromJson(raw).object()["grid"].toArray())
            for (const auto &n:row.toArray()) cells.append(char(n.toInt()));
        cells[i]=char(index);
        if (index==p.dictionary.size()) appendTerrain(raw,value);
        writeGrid(raw,{},cells,width);
        edits.apply(*this,map.name,[&](const Project &updated){
            for (const auto &other:updated.fixedScenes.value(map.name))
                if (other.placement==placement && other.symbol==symbol && other.terrainFile==path &&
                    other.area==p.area && other.grid.value(i)==index && matches(other.dictionary.value(index))) return;
            reject("Scene terrain verification failed: "+path);
        });
        return;
    }
    reject("Unknown scene: "+placement);
}

void Project::saveBinaryTerrain()
{
    if (map.grid.size()!=originalGrid.size()) reject("Terrain dimensions changed");
    Changes edits(root);
    auto &table=edits.edit(map.terrain);
    const bool embedded=gridFile==map.terrain;
    auto grid=embedded?originalGrid:edits.edit(gridFile);
    if (table!=originalTerrain || grid!=originalGrid) reject("Terrain changed: "+map.terrain);
    const int count=map.attributes.size();
    if (count<1 || count>256 || originalOthers.keys()!=map.otherGrids.keys())
        reject("Invalid terrain dictionary");
    for (int i=0;i<map.grid.size();++i) {
        const int index=map.grid.at(i);
        if (index<0 || index>=map.attributes.size() || index>255) reject("Invalid terrain index");
        grid[i]=char(index);
    }
    const auto record=mapSources.terrainRecords.value(map.terrain);
    const auto rows=MapSources::attributeRows(record);
    const bool numbered=record.value("attributes").isObject();
    bool changed=count!=rows.size();
    // Partial projects can omit script bodies. UI pickers resolve bindings against the project.
    static const QRegularExpression symbol(R"(^[A-Za-z_][A-Za-z0-9_]*\z)");
    for (int i=0;i<count;++i) {
        const auto &a=map.attributes[i];
        const auto row=i<rows.size()?rows.at(i).toObject():QJsonObject();
        if (row["blocksMovement"].toBool()!=a.blocked || row["water"].toBool()!=a.water ||
            row["step"].toString()!=a.step || row["interact"].toString()!=a.interact) changed=true;
        for (const auto &s:{a.step,a.interact})
            if (!s.isEmpty() && !symbol.match(s).hasMatch()) reject("Invalid event symbol: "+s);
    }
    if (changed) {
        for (auto row:rows) if (row.toObject().size()!=4) reject("Unexpected terrain fields");
        QByteArray body=numbered?"{":"[";
        for (int i=0;i<count;++i) {
            if (i) body+=",";
            body+=terrainRow(map.attributes[i],numbered,QString::number(i));
        }
        body+=numbered?"\n    }":"\n    ]";
        JsonFields::replace(table,{"attributes"},body.replace("\n",newline(table)));
    }
    for (auto it=map.otherGrids.cbegin();it!=map.otherGrids.cend();++it) {
        if (it.value()==originalOthers.value(it.key())) continue;
        if (it.value().size()!=grid.size()) reject("Unexpected grid size");
        for (uchar cell:it.value()) if (cell>=count) reject("Invalid regional terrain index");
        if (embedded) writeGrid(table,it.key(),it.value(),map.width);
        else {
            const auto file=mapSources.terrainGrids.value(map.terrain).value(it.key());
            if (edits.edit(file)!=originalOthers.value(it.key())) reject("Terrain changed: "+file);
            edits.next[file]=it.value();
        }
    }
    if (embedded) {
        if (grid!=originalGrid) writeGrid(table,mapSources.gridKey(map.terrain,region),grid,map.width);
    } else edits.next[gridFile]=grid;
    if (table==originalTerrain) edits.next.remove(map.terrain);
    auto disk=currentMaps(region);
    disk.load(map.name);
    if (disk.gridFile!=gridFile || disk.map.terrain!=map.terrain || disk.map.width!=map.width ||
        disk.map.height!=map.height || disk.mapSources.layoutPaths.value(map.name)!=mapSources.layoutPaths.value(map.name))
        reject("Rescan changed terrain: "+map.name);
    edits.apply(disk,map.name,[&](const Project &result){
        if (result.gridFile!=gridFile || result.map.terrain!=map.terrain || result.map.grid!=map.grid ||
            result.map.attributes!=map.attributes || result.map.otherGrids!=map.otherGrids) reject("Terrain verification failed: "+map.name);
    });
    mapSources.terrainRecords=disk.mapSources.terrainRecords;
    mapSources.inlineGrids=disk.mapSources.inlineGrids;
    firstTrigger=disk.firstTrigger;
    eventSites=disk.eventSites;
    eventMaps=disk.eventMaps;
    originalGrid=disk.originalGrid;
    originalOthers=disk.originalOthers;
    originalTerrain=disk.originalTerrain;
    savedAttributes=count;
}

void Project::extendLayout(int width,int height,bool blocked,bool requireGit)
{
    const auto issue=extensionIssue(width,height);
    if (!issue.isEmpty() || map.name.isEmpty()) reject(issue);
    const auto group=extensionGroup();
    Project disk;
    disk.open(root,region,localization);
    disk.load(map.name);
    if (disk.extensionGroup()!=group || disk.originalTerrain!=originalTerrain ||
        map.grid!=disk.map.grid || map.attributes.size()!=disk.map.attributes.size())
        reject("Layout changed. Rescan before extending.");
    const int w=map.width,h=map.height;
    Changes edits(root);
    QSet<QString> done;
    QHash<QString,int> fills;
    for (const auto &name:group) {
        disk.load(name);
        const auto &old=definitions.constFind(name)->layout;
        const auto &layout=disk.map;
        if (layout.width!=w || layout.height!=h || layout.layers!=old.layers || layout.terrain!=old.terrain)
            reject("Layout changed: "+name);
        const auto file=mapSources.layoutPaths.value(name);
        if (file!=disk.mapSources.layoutPaths.value(name) || mapSources.layoutPaths.values().count(file)!=1)
            reject("Changed or shared layout definition: "+name);
        auto &data=edits.edit(file);
        if (!mapSources.registry.isEmpty()) {
            auto obj=QJsonDocument::fromJson(data).object();
            if (obj.value("width").toInt()!=w || obj.value("height").toInt()!=h) reject(file);
            obj.insert("width",width);
            obj.insert("height",height);
            data=QJsonDocument(obj).toJson();
        } else {
            QRegularExpression tokens(R"([^\s{},]+)");
            auto it=tokens.globalMatch(QString::fromLatin1(data));
            for (int i=0;i<8;++i) it.next();
            const auto x=it.next(),y=it.next();
            if (!y.hasMatch() || x.captured().toInt(nullptr,0)!=w || y.captured().toInt(nullptr,0)!=h)
                reject("Layout size mismatch: "+name);
            auto size=[](int n){return "0x"+QByteArray::number(n,16).rightJustified(4,'0').toUpper();};
            data.replace(y.capturedStart(),y.capturedLength(),size(height));
            data.replace(x.capturedStart(),x.capturedLength(),size(width));
        }
        for (int z=0;z<3;++z) {
            const auto file=layout.layers[z];
            if (file.isEmpty() || done.contains(file)) continue;
            auto &layer=edits.edit(file);
            if (layer!=disk.originalLayers[z] || (name==map.name && (layer!=originalLayers[z] || map.cells[z]!=layout.cells[z])))
                reject("Layer changed: "+file);
            const auto blank=QByteArray::fromHex("ff03");
            QByteArray expanded;
            expanded.reserve(width*height*2);
            for (int row=0;row<h;++row) {
                expanded.append(layer.constData()+row*w*2,w*2);
                expanded+=blank.repeated(width-w);
            }
            expanded+=blank.repeated(width*(height-h));
            layer=expanded;
            done.insert(file);
        }
        const auto &symbol=disk.definitions.constFind(name)->grid;
        if (done.contains(symbol)) continue;
        const int fill=disk.eventIndex({blocked,false,{},{}});
        if (fill<0) reject("Cannot extend terrain table");
        fills.insert(symbol,fill);
        auto &terrain=edits.edit(layout.terrain);
        if (terrain!=disk.originalTerrain) reject("Terrain changed: "+layout.terrain);
        if (!disk.gridFile.isEmpty()) {
            if (fill>=disk.savedAttributes) appendTerrain(terrain,disk.map.attributes.at(fill));
            auto expand=[&](const QByteArray &grid){
                if (grid.size()!=w*h) reject("Unexpected grid size: "+layout.terrain);
                QByteArray out(width*height,char(fill));
                for (int row=0;row<h;++row) out.replace(row*width,w,grid.mid(row*w,w));
                return out;
            };
            const auto embedded=disk.mapSources.inlineGrids.value(layout.terrain);
            for (auto it=embedded.begin();it!=embedded.end();++it)
                writeGrid(terrain,it.key(),expand(it.value()),width);
            for (const auto &path:disk.mapSources.terrainGrids.value(layout.terrain)) {
                auto &grid=edits.edit(path);
                grid=expand(grid);
            }
        } else {
            if (fill>=disk.savedAttributes)
                terrain.insert(disk.appendAt,(disk.needsComma?QByteArray(","):QByteArray())+newline(terrain)+
                    "    { { "+(blocked?"true":"false")+", false, 0x0000, 0x0000 } },");
            growGrid(terrain,symbol,w,h,width,height,fill);
        }
        if (w!=width) {
            const QStringList files=mapSources.registry.isEmpty() && symbol.startsWith("gFomtmap_")?QStringList{mapSources.layoutFile,mapSources.terrainOwners.value(layout.terrain)}:
                QStringList{"include/map_terrain.hh"};
            for (const auto &file:files) changeGridDeclaration(edits.edit(file),name,symbol,w,width);
        }
        done.insert(symbol);
    }
    const auto name=map.name;
    const bool backup=requireGit || hasExtensionGit();
    ExpansionHistory history(*this);
    if (backup) history.snapshot(*this,edits,width,height);
    edits.apply(*this,name,[&](const Project &result){
        for (const auto &code:regions) {
            Project check=result.currentMaps(code);
            for (const auto &id:group) {
                check.load(id);
                const auto &out=check.map;
                const int fill=fills.value(check.definitions.constFind(id)->grid,-1);
                if (out.width!=width || out.height!=height || out.grid.last()!=fill) reject(id);
                const auto &attr=out.attributes.at(fill);
                if (attr.blocked!=blocked || attr.water || !attr.interact.isEmpty() || !attr.step.isEmpty()) reject(id);
            }
        }
        if (backup) history.save();
    });
}

void Project::duplicateLayout(const QString &name)
{
    if (!QRegularExpression("^[a-z][a-z0-9]*(_[a-z0-9]+)*$").match(name).hasMatch() ||
        name.size()>40 || names.contains(name) || name=="count") reject("Invalid layout name: "+name);
    Changes changes(root);
    const auto data="data/maps/"+name, graphics="graphics/maps/"+name;
    const bool grouped=!mapSources.locations.isEmpty() ||
        mapSources.layoutPaths.value(map.name).contains("/layouts/");
    const auto layoutDir=grouped?data+"/layouts/normal":data;
    const auto stem=symbolStem(name);
    QStringList receipt;
    const auto dataFile=mapSources.layoutFile;
    auto graphicsFile=definitions.value(map.name).graphicsFile;
    static const QRegularExpression regional(R"(\.(jp|us|eu|de)\.c$)");
    // A shared include may be emitted from a different unit in another region.
    if (graphicsFile.contains(regional)) {
        const auto fields=mapSources.fields(root,map.name);
        for (const auto &code:regions) {
            if (code==region) continue;
            MapSources other;
            other.scan(root,code,localization);
            for (const auto &symbol:fields.mid(3,3)) {
                const auto candidate=other.graphics.value(symbol);
                if (candidate.source.endsWith(".inc") && candidate.source==mapSources.graphics.value(symbol).source &&
                    candidate.unit.endsWith(".c") && !candidate.unit.contains(regional)) {
                    graphicsFile=candidate.unit;
                    break;
                }
            }
            if (!graphicsFile.contains(regional)) break;
        }
    }
    if (!graphicsFile.endsWith(".c") || graphicsFile.contains(regional))
        reject("Need a shared graphics translation unit to register layers: "+graphicsFile);
    auto &maps=changes.edit(dataFile);
    auto &ids=changes.edit(enumFile);
    auto &images=changes.edit(graphicsFile);
    auto &rules=changes.edit(rulesFile);
    const auto id="MAP_DATA_"+name.toUpper().toLatin1();
    if (ids.contains(id+",") || ids.contains(id+" ") || images.contains(stem+"TilemapLayer") || maps.contains(stem+"TerrainGrid")) reject(name);
    const bool json=!mapSources.registry.isEmpty();
    const auto file=mapSources.layoutPaths.value(map.name);
    if (QFileInfo(root+'/'+file).canonicalFilePath()!=root+'/'+file) reject(file);
    auto layout=bytes(root+'/'+file);
    auto obj=QJsonDocument::fromJson(layout).object();
    const auto fields=mapSources.fields(root,map.name);
    auto substitute=[&](int index,QByteArray replacement){
        if (json) {
            if (index<6) {
                auto layers=obj.value("layers").toArray();
                layers.replace(index-3,QString::fromLatin1(replacement));
                obj.insert("layers",layers);
            } else obj.insert(index==6?"terrainAttributes":"terrainGrid",QString::fromLatin1(replacement));
            return;
        }
        const auto original=fields.at(index).toLatin1();
        if (layout.count(original)!=1) reject("Shared or ambiguous symbol: "+original);
        layout.replace(original,replacement);
    };
    QByteArray declarations,resources,codecs;
    bool needsGraphicsDir=false;
    for (int i=0;i<3;++i) {
        const auto layer=map.layers.at(i);
        if (layer.isEmpty()) continue;
        const auto symbol=stem+"TilemapLayer"+QByteArray::number(i)+"Lz";
        const bool local=layer.startsWith("data/maps/");
        needsGraphicsDir|=!local;
        const auto path=(local?layoutDir+"/layer_":graphics+"/"+name+"_layer_")+QString::number(i)+".map";
        substitute(3+i,symbol);
        changes.create(path,bytes(root+'/'+layer));
        declarations+="extern u8 const "+symbol+"[];\n";
        if (!resources.isEmpty()) resources+='\n';
        resources+="const u8 "+symbol+"[] = INCBIN_U8(\""+path.toLatin1()+".lz\");\n";
        const auto target=layer.toLatin1()+".lz: FOMT_LZ_ENCODE :=";
        QByteArray rule;
        for (const auto &line:rules.split('\n'))
            if (QByteArray(line).replace("$(MAP_DATA_SOURCE_DIR)/","graphics/maps/").startsWith(target))
                rule=line.mid(line.indexOf(": FOMT_LZ_ENCODE")).trimmed();
        if (rule.isEmpty()) reject("Missing compression rule: "+layer);
        codecs+=path.toLatin1()+".lz"+rule+"\n";
    }
    if (resources.isEmpty()) reject("Missing layers");
    if (!map.terrain.isEmpty()) {
        auto body=bytes(root+'/'+map.terrain);
        const auto attrs=stem+"TerrainAttributes",grid=stem+"TerrainGrid";
        QString include=data+"/terrain.inc";
        if (!gridFile.isEmpty()) {
            if (body!=originalTerrain || map.grid.size()!=map.width*map.height) reject("Rescan terrain: "+map.terrain);
            const auto relative=layoutDir.mid(QString("data/maps/").size())+"/terrain.json";
            obj.insert("terrain",relative);
            body.replace(fields[6].toLatin1(),attrs);
            body.replace(fields[7].toLatin1(),grid);
            changes.create(layoutDir+"/terrain.json",body);
            for (const auto &path:mapSources.terrainGrids.value(map.terrain)) {
                const auto source=root+'/'+path;
                if (QFileInfo(source).canonicalFilePath()!=source) reject(path);
                const auto binary=bytes(source);
                if (binary.size()!=map.width*map.height) reject(path);
                changes.create(layoutDir+'/'+QFileInfo(path).fileName(),binary);
            }
            include="generated/maps/"+relative.chopped(4)+"inc";
        } else {
            if (body.count("FieldRenderTileAttributes const ")!=1 || body.count("u8 const ")!=1)
                reject("Expected one terrain grid");
            body.replace(fields[6].toLatin1(),attrs);
            body.replace(fields[7].toLatin1(),grid);
            substitute(6,attrs);
            substitute(7,grid);
            changes.create(include,body);
        }
        const auto decl="extern FieldRenderTileAttributes const "+attrs+"[];\nextern u8 const "+grid+
            "[]["+QByteArray::number(map.width)+"];\n";
        auto &terrain=changes.edit(mapSources.terrainOwners.value(map.terrain));
        auto &header=changes.edit("include/map_terrain.hh");
        const auto end=header.lastIndexOf('}');
        if (end<0) reject("Missing extern block in map_terrain.hh");
        insert(header,receipt,header.mid(end),decl);
        insert(terrain,receipt,{},"#include \""+include.toLatin1()+"\"\n");
    }
    insert(maps,receipt,"MapData const gMapData[MAP_DATA_COUNT]",declarations);
    if (json) {
        changes.create(layoutDir+"/layout.json",QJsonDocument(obj).toJson());
        auto &registry=changes.edit(mapSources.registry);
        auto index=QJsonDocument::fromJson(registry).object();
        auto entries=index.value("layouts").toObject();
        if (entries.contains(QString::fromLatin1(id)) || entries.size()!=names.size()) reject(mapSources.registry);
        entries.insert(QString::fromLatin1(id),layoutDir.mid(QString("data/maps/").size())+"/layout.json");
        index.insert("layouts",entries);
        registry=layoutRegistry(index,QStringList(names)<<name,registry);
    } else {
        changes.create(data+"/layout.inc",layout);
        const auto last="#include \"data/maps/"+names.last().toLatin1()+"/layout.inc\"";
        const int close=maps.indexOf("};",maps.indexOf(last));
        if (!maps.contains(last) || close<0) reject(dataFile);
        auto tail=maps.mid(close);
        insert(maps,receipt,tail,"#include \""+data.toLatin1()+"/layout.inc\"\n");
    }
    insert(ids,receipt,"    MAP_DATA_COUNT,","    "+id+" = "+QByteArray::number(names.size())+",\n");
    insert(images,receipt,{},resources);
    insert(rules,receipt,"%.lz: % $(FOMT_LZ_TOOL)",codecs);
    QStringList created;
    try {
        QStringList dirs={data};
        if (needsGraphicsDir) dirs<<graphics;
        if (grouped) dirs<<data+"/layouts"<<layoutDir;
        for (const auto &dir:dirs) {
            QDir parent(QFileInfo(root+'/'+dir).absolutePath());
            if (parent.canonicalPath()!=parent.absolutePath() || !parent.mkdir(QFileInfo(dir).fileName())) reject(dir);
            created.prepend(dir);
        }
        changes.apply(*this,name);
        editorSettings().setValue(registrationKey(root,name),receipt);
    } catch (...) {
        for (const auto &dir:created) QDir(root).rmdir(dir);
        throw;
    }
}

void Project::redirectLocation(QString token,QString layout,QString winter,QMap<int,QString> levels)
{
    const auto path=mapSources.locationPaths.value(token);
    if (path.isEmpty() || mapSources.winter.contains(token)!=(!winter.isEmpty()) ||
        levels.keys()!=mapSources.levels.value(token).keys()) reject("Invalid location: "+token);
    Changes changes(root);
    auto &body=changes.edit(path);
    if (body!=mapSources.locationBytes.value(token)) reject("Changed on disk: "+path);
    auto row=QJsonDocument::fromJson(body).object();
    auto replace=[&](QJsonObject &obj,QString key,QString name) {
        if (!names.contains(name)) reject("Unknown layout: "+name);
        auto id="MAP_DATA_"+name.toUpper();
        obj.insert(key,id);
        const auto pattern=QRegularExpression("\""+key+"\"\\s*:\\s*\"(MAP_DATA_[A-Z0-9_]+)\"");
        const auto m=pattern.match(QString::fromLatin1(body));
        if (m.hasMatch()) body.replace(m.capturedStart(1),m.capturedLength(1),id.toLatin1());
    };
    replace(row,"layout",layout);
    if (!winter.isEmpty()) replace(row,"winter",winter);
    if (!levels.isEmpty()) {
        auto values=row.value("levels").toObject();
        for (auto it=levels.begin();it!=levels.end();++it) replace(values,QString::number(it.key()),it.value());
        row.insert("levels",values);
    }
    if (QJsonDocument::fromJson(body).object()!=row) reject("Ambiguous location: "+path);
    if (body==mapSources.locationBytes.value(token)) return;
    const auto target=map.name;
    changes.apply(*this,target,[&](const Project &result){
        if (result.mapSources.locationPaths.value(token)!=path || result.mapSources.regular.value(token)!=layout ||
            result.mapSources.winter.value(token)!=winter || result.mapSources.levels.value(token)!=levels)
            reject("Location changed: "+token);
    });
}

void Project::removeLayout()
{
    const auto name=map.name;
    for (const auto &token:mapSources.locations)
        if (mapSources.usesLayout(token,name)) reject(mapSources.locationPaths.value(token)+": "+token+" -> "+name);
    if (names.size()<2 || names.last()!=name || !QRegularExpression("^[a-z][a-z0-9_]*$").match(name).hasMatch())
        reject("Only the last added layout can be removed");
    Changes changes(root);
    const auto dataFile=mapSources.layoutFile;
    QStringList files={dataFile,enumFile,definitions.value(name).graphicsFile,rulesFile};
    const bool json=!mapSources.registry.isEmpty();
    auto receipt=editorSettings().value(registrationKey(root,name)).toStringList();
    const bool native=!receipt.isEmpty();
    if (!map.terrain.isEmpty()) {
        files<<mapSources.terrainOwners.value(map.terrain);
        if (json || native) files<<"include/map_terrain.hh";
    }
    QRegularExpression ref("\\bMAP_DATA_"+name.toUpper()+"\\b|\\bgFomtmap_"+name+"_|(?:data|graphics)/maps/"+name+"/");
    ref.setPattern(ref.pattern()+"|generated/maps/"+name+"/");
    ref.setPattern(ref.pattern()+"|\\b"+QString::fromLatin1(symbolStem(name))+
                   "(?:TerrainGrid|TerrainAttributes|TilemapLayer\\d+Lz)\\b");
    for (const auto &file:files) {
        auto &body=changes.edit(file);
        if (native) {
            const auto lines=body.split('\n');
            QByteArray kept;
            int removed=0;
            for (int i=0;i<lines.size();++i) {
                const auto &line=lines[i];
                if (ref.match(QString::fromUtf8(line)).hasMatch()) {
                    if (!receipt.removeOne(registrationHash(line))) reject("Changed or referenced: "+file);
                    if (file==definitions.value(name).graphicsFile && i+2<lines.size() &&
                        lines[i+1].trimmed().isEmpty() && ref.match(QString::fromUtf8(lines[i+2])).hasMatch()) ++i;
                    ++removed;
                } else {
                    kept+=line;
                    if (i+1<lines.size()) kept+='\n';
                }
            }
            if (!removed) reject("Missing registration: "+file);
            body=kept;
            continue;
        }
        const auto mark=marker(name,file==rulesFile);
        for (int n=file==dataFile && !json?2:1;n;--n) {
            const auto start=body.indexOf(mark);
            const auto begin=body.indexOf('\n',start)+1;
            const auto end=body.indexOf(mark+"end",begin);
            const auto stop=body.indexOf('\n',end)+1;
            if (start<0 || begin<=0 || end<begin || stop<=end ||
                checksum(body.mid(begin,end-begin).replace("\r\n","\n"))!=body.mid(start+mark.size(),64))
                reject("Not an intact editor registration: "+file);
            body.remove(start,stop-start);
        }
        if (ref.match(QString::fromUtf8(body)).hasMatch()) reject("Still referenced: "+file);
    }
    if (!receipt.isEmpty()) reject("Incomplete registration: "+name);
    if (json) {
        auto &registry=changes.edit(mapSources.registry);
        auto index=QJsonDocument::fromJson(registry).object();
        auto entries=index.value("layouts").toObject();
        if ("data/maps/"+entries.take("MAP_DATA_"+name.toUpper()).toString()!=mapSources.layoutPaths.value(name)) reject(name);
        index.insert("layouts",entries);
        registry=layoutRegistry(index,names.mid(0,names.size()-1),registry);
        files<<mapSources.registry;
    }
    files<<mapSources.layoutPaths.value(name)<<"data/maps/"+name+"/terrain.inc";
    if (!gridFile.isEmpty()) files<<map.terrain;
    auto refs=references(root,ref,files);
    if (!refs.isEmpty()) reject("Referenced by:\n"+refs.join('\n'));
    changes.apply(*this,names.at(names.size()-2));
    editorSettings().remove(registrationKey(root,name));
}
