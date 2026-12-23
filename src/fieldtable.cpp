#include "fieldtable.h"
#include <QDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <stdexcept>

namespace {
const QString records="/src/field_item_records.c", definitions="/include/field_item_records.h";
const QStringList groups{"SPRING","SUMMER","FALL","WINTER","SHARED"};
QString slotName(int season,int n)
{
    return "FIELD_ITEM_"+groups[season]+"_SLOT_"+QString::number(n).rightJustified(2,'0');
}
QSize sizeOf(const QString &kind)
{
    if (kind=="HUGE_STONE") return {48,32};
    if (kind=="STUMP" || kind=="LARGE_STONE") return {32,32};
    return {16,16};
}
QString readText(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto data=file.readAll();
    const auto text=QString::fromUtf8(data);
    return text.toUtf8()==data?text:QString();
}
void writeText(const QString &path,const QString &text)
{
    QSaveFile file(path);
    const auto data=text.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(data)!=data.size() || !file.commit())
        throw std::runtime_error((path+": "+file.errorString()).toStdString());
}
}
FieldTable FieldTable::read(const QString &root)
{
    FieldTable table;
    table.source=readText(root+records);
    table.header=readText(root+definitions);
    if (table.source.contains("generated/maps/field_items.inc")) {
        try {
            table.parseLocations(root);
            table.valid=true;
        } catch (const std::runtime_error &e) {
            table.error=QString::fromUtf8(e.what());
            table.rows.clear();
        }
    } else table.parse();
    return table;
}

int FieldTable::changes(const FieldTable &before) const
{
    int n=(source!=before.source)+(header!=before.header);
    for (auto it=documents.begin();it!=documents.end();++it)
        n+=it.value()!=before.documents.value(it.key());
    for (const auto &path:before.documents.keys()) n+=!documents.contains(path);
    return n;
}

QString FieldTable::site(const QString &slot) const
{
    const auto path=paths.value(slot);
    const auto text=path.isEmpty()?source:documents.value(path);
    const int at=text.indexOf(slot);
    if (at<0) return {};
    return (path.isEmpty()?records.mid(1):path)+":"+QString::number(1+text.left(at).count('\n'));
}

void FieldTable::parseLocations(const QString &root)
{
    const auto base=QDir(root).canonicalPath()+"/";
    auto require=[](bool ok,const QString &where){
        if (!ok) throw std::runtime_error(("Invalid field item data: "+where).toStdString());
    };
    auto file=[&](const QString &path){
        const auto full=base+path;
        require(QFileInfo(full).canonicalFilePath()==full,path);
        const auto text=readText(full);
        require(!text.isEmpty(),path);
        bindings.insert(path,text);
        return text;
    };
    const QString maps="data/maps/";
    auto json=[&](const QString &path){
        const auto object=QJsonDocument::fromJson(file(path).toUtf8()).object();
        require(!object.isEmpty(),path);
        return object;
    };
    const auto registry=json(maps+"registry.json");
    const auto layouts=registry["layouts"].toObject();
    const auto locations=registry["locations"].toArray();
    const auto constants=file("include/constants/maps.h");
    const QString tool="tools/mapcompiler/mapcompiler.cpp";
    if (QFileInfo::exists(base+tool))
        supportsEmpty=file(tool).contains(QRegularExpression(R"(0\s*,\s*MAP_NONE\s*,\s*0\s*,\s*0)"));
    QMap<QString,Row> found;
    for (const auto &dir:QDir(base+maps).entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
        const auto path=maps+dir+"/field_items.json";
        if (!QFileInfo::exists(base+path) && !locations.contains(dir+"/map.json")) continue;
        require(locations.contains(dir+"/map.json"),path);
        const auto location=json(maps+dir+"/map.json");
        const auto map=location["map"].toString();
        require(constants.contains(QRegularExpression("(?m)^\\s*"+QRegularExpression::escape(map)+"\\s*=")),path+" "+map);
        auto dimensions=[&](QString key){
            const auto symbol=location[key].toString();
            require(layouts.contains(symbol),path+" "+symbol);
            const auto layout=json(maps+layouts[symbol].toString());
            const int w=layout["width"].toInt(),h=layout["height"].toInt();
            require(w>0 && h>0 && w<=65535 && h<=65535,path+" "+symbol);
            return QSize(w,h)*8;
        };
        const auto normal=dimensions("layout");
        const auto winter=location.contains("winter")?dimensions("winter"):normal;
        require(!destinations.contains(map),path+" "+map);
        destinations[map]=path;
        normalSizes[map]=normal;
        winterSizes[map]=winter;
        if (!QFileInfo::exists(base+path)) continue;
        const auto data=json(path);
        const auto text=bindings.take(path);
        documents.insert(path,text);
        int keys=data.size();
        for (const auto &group:data.keys()) {
            const int season=groups.indexOf(group.toUpper());
            require(season>=0 && groups[season].toLower()==group && data[group].isObject(),path+" "+group);
            const auto entries=data[group].toObject();
            keys+=3*entries.size();
            for (const auto &slot:entries.keys()) {
                const auto where=path+" "+slot;
                const auto entry=entries[slot].toObject();
                const int index=slot.section('_',-1).toInt();
                require(slot==slotName(season,index) && !found.contains(slot),where);
                if (entries[slot].isNull()) {
                    require(supportsEmpty,where+" MAP_NONE");
                    keys-=2;
                    paths.insert(slot,path);
                    found.insert(slot,{slot,{},"MAP_NONE",season,{},0,0});
                    continue;
                }
                require(entry.size()==2,where);
                const auto item=entry["item"].toString();
                const auto kind=item.mid(11);
                require(item=="FIELD_ITEM_"+kind && options(slot).contains(kind) &&
                        header.contains(QRegularExpression("(?m)^\\s*"+item+"\\s*=")),where+" "+item);
                if (kind=="APPLE") require(map=="MAP_FARM",where);
                const auto xy=entry["positionPixels"].toArray();
                const auto bounds=season==4?normal.boundedTo(winter):season==3?winter:normal;
                const int x=xy[0].toInt(-1),y=xy[1].toInt(-1);
                const auto size=sizeOf(kind);
                require(xy.size()==2 && x>=0 && y>=0 && x<=32767 && y<=32767 && x<=bounds.width()-size.width() &&
                        y<=bounds.height()-size.height(),where+" positionPixels");
                paths.insert(slot,path);
                limits.insert(slot,bounds);
                found.insert(slot,{slot,kind,map,season,QRect({x,y},size),0,0});
            }
        }
        // QJsonObject collapses duplicate keys. This schema has only literal identifier keys.
        require(text.count(QRegularExpression(R"re("[^"\\]*"\s*:)re"))==keys,path+" duplicate key");
    }
    for (int s=0;s<groups.size();++s) {
        int i=0;
        while (found.contains(slotName(s,i))) rows.append(found.take(slotName(s,i++)));
        require(!header.contains("#define "+slotName(s,i)+" "),slotName(s,i)+" missing");
        require(s==4?i==20:s==2?i==36:i<=36,groups[s]);
    }
    require(found.isEmpty(),found.isEmpty()?QString():found.firstKey());
    require(macros(),definitions);
}

bool FieldTable::replaceItem(const Row &target,const QString &kind,QRect rect)
{
    auto &text=documents[paths.value(target.slot)];
    const auto block=QRegularExpression("\""+target.slot+R"("\s*:\s*\{([^{}]*)\})").match(text);
    auto body=block.captured(1);
    const auto pos=QRegularExpression(R"("positionPixels"\s*:\s*\[\s*(\d+)\s*,\s*(\d+)\s*\])").match(body);
    if (!pos.hasMatch() || !body.contains("\"FIELD_ITEM_"+target.kind+"\"")) return false;
    body.replace(pos.capturedStart(2),pos.capturedLength(2),QString::number(rect.y()));
    body.replace(pos.capturedStart(1),pos.capturedLength(1),QString::number(rect.x()));
    body.replace("\"FIELD_ITEM_"+target.kind+"\"","\"FIELD_ITEM_"+kind+"\"");
    text.replace(block.capturedStart(1),block.capturedLength(1),body);
    const auto slot=target.slot;
    for (auto &row:rows) if (row.slot==slot) {
        row.kind=kind;
        row.area=rect;
        return true;
    }
    return false;
}

QStringList FieldTable::options(const QString &slot) const
{
    if (slot.startsWith("FIELD_ITEM_SHARED_")) return {"BRANCHES","STUMP","LARGE_STONE","HUGE_STONE"};
    if (slot.startsWith("FIELD_ITEM_FALL_") && slot.section('_',-1).toInt()>=33) return {"APPLE"};
    return kinds("MAP_FOREST",0);
}

bool FieldTable::transfer(const Row &row,const QString &file,const QString &kind,QPoint pos)
{
    const auto old=paths.value(row.slot);
    const auto group=groups.at(row.season).toLower();
    auto updated=documents;
    // Rebuild only the affected group in numeric slot order, keeping unrelated groups verbatim.
    auto update=[&](QString path,bool insert){
        auto text=updated.value(path,"{\n}\n");
        auto obj=QJsonDocument::fromJson(text.toUtf8()).object();
        auto entries=obj.value(group).toObject();
        if (insert) {
            if (kind.isEmpty()) entries[row.slot]=QJsonValue::Null;
            else entries[row.slot]=QJsonObject{{"item","FIELD_ITEM_"+kind},{"positionPixels",QJsonArray{pos.x(),pos.y()}}};
        } else entries.remove(row.slot);
        const QString nl=text.contains("\r\n")?"\r\n":"\n";
        QStringList lines;
        for (const auto &key:entries.keys()) {
            QString line="        \""+key+"\": ";
            if (entries[key].isNull()) line+="null";
            else {
                const auto e=entries[key].toObject();
                const auto xy=e["positionPixels"].toArray();
                line+="{"+nl+"            \"item\": \""+e["item"].toString()+"\","+nl+
                      QString("            \"positionPixels\": [%1, %2]").arg(xy.at(0).toInt()).arg(xy.at(1).toInt())+nl+"        }";
            }
            lines<<line;
        }
        const QString body=lines.isEmpty()?QString("{}"):"{"+nl+lines.join(","+nl)+nl+"    }";
        if (obj.contains(group)) {
            const int start=text.indexOf('{',text.indexOf('"'+group+'"'));
            if (start<0) return false;
            int depth=1,end=start+1;
            while (end<text.size() && depth) {
                if (text[end]=='{') ++depth;
                if (text[end]=='}') --depth;
                ++end;
            }
            if (depth) return false;
            text.replace(start,end-start,body);
        } else {
            int at=text.lastIndexOf('}');
            while (at>0 && text[at-1].isSpace()) --at;
            text=text.left(at)+(obj.isEmpty()?"":",")+nl+"    \""+group+"\": "+body+nl+"}"+nl;
        }
        obj[group]=entries;
        if (QJsonDocument::fromJson(text.toUtf8()).object()!=obj) return false;
        updated[path]=text;
        return true;
    };
    if (file!=old && !update(old,false)) return false;
    if (!update(file,true)) return false;
    documents=updated;
    paths[row.slot]=file;
    return true;
}

QString FieldTable::assign(QString slot,QString map,QString kind,QPoint pos)
{
    const QString invalid="Invalid item position or season";
    if (!valid || !fixedSlots()) return invalid;
    for (auto &row:rows) {
        if (row.slot!=slot) continue;
        const int season=row.season;
        const bool clear=kind.isEmpty();
        if (clear) {
            if (!supportsEmpty || row.kind.isEmpty()) return "Fixed save slots";
            map="MAP_NONE";
        } else {
            if (!destinations.contains(map) || !options(slot).contains(kind) ||
                (kind=="APPLE" && map!="MAP_FARM")) return invalid;
            const auto normal=normalSizes.value(map),winter=winterSizes.value(map);
            const auto bounds=season==4?normal.boundedTo(winter):season==3?winter:normal;
            const QRect rect(pos,sizeOf(kind));
            if (pos.x()>32767 || pos.y()>32767 || !QRect({},bounds).contains(rect)) return invalid;
            QSet<QString> types;
            for (const auto &other:std::as_const(rows)) {
                if (other.slot==slot || other.map!=map) continue;
                if (other.season==season) types.insert(other.kind);
                if ((season==4 || other.season==4 || other.season==season) && other.area.intersects(rect))
                    return "Field items overlap";
            }
            if (season!=4 && !types.contains(kind) && types.size()>=(map=="MAP_NORTH_SIDE_TOWN"?3:6))
                return "No free item palette";
            if (row.map==map) return replaceItem(row,kind,rect)?QString():invalid;
        }
        if (!transfer(row,clear?paths.value(slot):destinations.value(map),kind,pos)) return invalid;
        row.map=map;
        row.kind=kind;
        row.area=clear?QRect():QRect(pos,sizeOf(kind));
        return {};
    }
    return invalid;
}

void FieldTable::parse()
{
    rows.clear();
    static const QRegularExpression pattern(
        R"(^[ \t]*\[(FIELD_ITEM_(SPRING|SUMMER|FALL|WINTER|SHARED)_SLOT_\d+)\]\s*=\s*\{\s*FIELD_ITEM_(\w+),\s*(MAP_\w+),\s*X\(\s*(\d+)\s*\),\s*Y\(\s*(\d+)\s*\)\s*\},)",QRegularExpression::MultilineOption);
    int count[5]={},last=0;
    valid=true;
    for (auto it=pattern.globalMatch(source);it.hasNext();) {
        const auto m=it.next();
        const int season=groups.indexOf(m.captured(2)),index=count[season]++;
        const auto kind=m.captured(3);
        if (season<last || m.captured(1)!=slotName(season,index)) valid=false;
        last=season;
        rows.append({m.captured(1),kind,m.captured(4),season,
            QRect({m.captured(5).toInt(),m.captured(6).toInt()},sizeOf(kind)),
            int(m.capturedStart()),int(m.capturedLength())});
    }
    valid=valid && source.count("[FIELD_ITEM_")==rows.size() && count[2]==36 && count[4]==20
        && count[0]<=36 && count[1]<=36 && count[3]<=36 && macros();
}

// Verify the table's symbolic indices. On append only the absolute bases of
// later ranges move. Their relative save bits and shared durability stay put.
bool FieldTable::macros(int grow)
{
    auto lines=header.split('\n');
    const auto hex=[](int n){return "0x"+QString::number(n,16).toUpper().rightJustified(2,'0');};
    int at=0,base=0;
    while (at<lines.size() && !lines[at].startsWith("#define FIELD_ITEM_RECORD_SPRING_BEGIN ")) ++at;
    for (int s=0;s<5;++s) {
        const QString prefix="FIELD_ITEM_RECORD_"+groups[s],begin=prefix+"_BEGIN";
        const int n=std::count_if(rows.begin(),rows.end(),[s](const Row &r){return r.season==s;});
        const int shift=grow>=0 && s>grow;
        auto check=[&](QString name,QString value,int index,QString next,int delta){
            while (at<lines.size() && !lines[at].startsWith("#define FIELD_ITEM_")) ++at;
            if (at>=lines.size()) return false;
            auto &line=lines[at++];
            if (line.simplified()!="#define "+name+" "+value+" /* "+hex(index)+" */") return false;
            if (delta) {
                line.replace(line.lastIndexOf(hex(index)),4,hex(index+delta));
                line.replace(line.indexOf(value),value.size(),next);
            }
            return true;
        };
        if (!check(begin,hex(base),base,hex(base+shift),shift)) return false;
        auto offset=[&](int i){return i?"("+begin+" + "+QString::number(i)+")":begin;};
        for (int i=0;i<n;++i) {
            if (s==2 && i==33 && !check(prefix+"_APPLES_BEGIN",slotName(2,33),base+33,slotName(2,33),shift)) return false;
            if (!check(slotName(s,i),offset(i),base+i,offset(i),shift)) return false;
        }
        if (s==2) {
            const auto apples=prefix+"_APPLES_BEGIN";
            const auto end="("+apples+" + 3)";
            if (!check(prefix+"_APPLES_END",end,base+36,end,shift)) return false;
        }
        if (s==grow) {
            const QString eol=header.contains("\r\n")?"\r":"";
            lines.insert(at++,("#define "+slotName(s,n)).leftJustified(44)+offset(n).leftJustified(43)+"/* "+hex(base+n)+" */"+eol);
        }
        if (!check(prefix+"_END",offset(n),base+n,offset(n+(s==grow)),shift+(s==grow))) return false;
        base+=n;
    }
    if (grow>=0) header=lines.join('\n');
    return true;
}

QStringList FieldTable::kinds(const QString &map,int season)
{
    if (map=="MAP_FARM") return season==2?QStringList{"APPLE"}:QStringList{};
    const bool hill=map=="MAP_MOTHERS_HILL_MIDDLE";
    if (season==4) {
        if (hill) return {"BRANCHES","STUMP","LARGE_STONE","HUGE_STONE"};
        if (map=="MAP_FOREST") return {"BRANCHES","STUMP"};
        return {};
    }
    if (!hill && map!="MAP_FOREST" && map!="MAP_BEHIND_CHURCH" && map!="MAP_MINERAL_BEACH"
        && !(map=="MAP_NORTH_SIDE_TOWN" && season!=3)) return {};
    return {"BAMBOO_SHOOT","WILD_GRAPES","MUSHROOM","POISONOUS_MUSHROOM","TRUFFLE",
        "BLUE_GRASS","GREEN_GRASS","RED_GRASS","YELLOW_GRASS","ORANGE_GRASS","PURPLE_GRASS",
        "INDIGO_GRASS","WHITE_GRASS","MOON_DROP","PINK_CAT","MAGIC_BLUE","TOY"};
}

QString FieldTable::change(QString &slot,const QString &map,const QString &kind,int season,QPoint pos,QSize bounds)
{
    const QString invalid="Unsupported field item table";
    if (!valid || season<0 || season>4) return invalid;
    const Row *target=nullptr,*last=nullptr;
    int n=0;
    QSet<QString> types;
    const QRect rect(pos,sizeOf(kind));
    const bool adding=slot.isEmpty();
    if (fixedSlots() && (adding || kind.isEmpty())) return "Fixed save slots";
    if (fixedSlots()) {
        for (const auto &row:rows) if (row.slot==slot && row.map==map && row.season==season) {
            if (!QRect({},bounds).contains(QRect(pos,sizeOf(kind)))) return "Invalid item position or season";
            return assign(slot,map,kind,pos);
        }
        return invalid;
    }
    if (!kind.isEmpty() && (!kinds(map,season).contains(kind) || !QRect({},bounds).contains(rect)))
        return "Invalid item position or season";
    for (const auto &row:rows) {
        if (row.season==season) {
            ++n;
            last=&row;
            if (!adding && row.slot==slot && row.map==map &&
                (kind.isEmpty() || kind==row.kind)) target=&row;
            if (adding && !target && row.map=="MAP_NONE" &&
                (season==4?row.kind==kind:(row.kind=="APPLE")== (kind=="APPLE"))) target=&row;
        }
        if (row.map!=map || row.slot==slot || kind.isEmpty()) continue;
        if (row.season==season) types.insert(row.kind);
        if ((season==4 || row.season==4 || row.season==season) && row.area.intersects(rect))
            return "Field items overlap";
    }
    if (!last || (!adding && !target)) return invalid;
    if (adding && !target && (n>=36 || season==4 || kind=="APPLE")) return "No compatible save slot";
    if ((adding || (target && target->kind!=kind)) && season!=4 && !types.contains(kind) && types.size()>=(map=="MAP_NORTH_SIDE_TOWN"?3:6))
        return "No free item palette";
    if (kind.isEmpty()) {
        if (!target || adding) return invalid;
        source.replace(source.indexOf(map,target->start),map.size(),"MAP_NONE");
    } else {
        slot=target?target->slot:slotName(season,n);
        const auto line=("    ["+slot+"]").leftJustified(32)+"= { "+("FIELD_ITEM_"+kind+",").leftJustified(26)
            +(map+",").leftJustified(25)+QString("X(%1), Y(%2) },").arg(pos.x(),4).arg(pos.y(),3);
        if (target) source.replace(target->start,target->length,line);
        else {
            if (!macros(season)) return invalid;
            source.insert(last->start+last->length,(source.contains("\r\n")?"\r\n":"\n")+line);
        }
    }
    parse();
    return valid?QString():invalid;
}

void FieldTable::save(const QString &root,const FieldTable &before) const
{
    if (!changes(before)) return;
    if (fixedSlots() || before.fixedSlots()) {
        const auto disk=read(root);
        if (!valid || !disk.valid || disk.changes(before) || disk.bindings!=before.bindings ||
            bindings!=before.bindings || paths.keys()!=before.paths.keys() || source!=before.source || header!=before.header)
            throw std::runtime_error("Field item sources or slot bindings changed externally");
        QStringList saved;
        try {
            for (const auto &path:documents.keys()) {
                if (documents[path]==before.documents[path]) continue;
                const auto full=root+'/'+path;
                if (!before.documents.contains(path)) {
                    QFile out(full);
                    const auto bytes=documents[path].toUtf8();
                    if (QFileInfo(full).absoluteDir().canonicalPath()!=QFileInfo(full).absolutePath() ||
                        !out.open(QIODevice::WriteOnly|QIODevice::NewOnly)) throw std::runtime_error(path.toStdString());
                    if (out.write(bytes)!=bytes.size() || !out.flush()) {
                        out.remove();
                        throw std::runtime_error(path.toStdString());
                    }
                } else {
                    if (QFileInfo(full).canonicalFilePath()!=full || readText(full)!=before.documents[path])
                        throw std::runtime_error(path.toStdString());
                    writeText(full,documents[path]);
                }
                saved.append(path);
            }
            const auto check=read(root);
            if (!check.valid || check.changes(*this) || check.bindings!=bindings)
                throw std::runtime_error(("Field item verification failed "+check.error).toStdString());
        } catch (...) {
            for (const auto &path:saved) {
                const auto full=root+'/'+path;
                if (readText(full)!=documents[path]) continue;
                if (before.documents.contains(path)) writeText(full,before.documents[path]);
                else QFile::remove(full);
            }
            throw;
        }
        return;
    }
    const auto c=root+records,h=root+definitions;
    for (const auto &path:{c,h})
        if (!QFileInfo(path).canonicalFilePath().startsWith(QDir(root).canonicalPath()+"/"))
            throw std::runtime_error(path.toStdString());
    if (!valid || readText(c)!=before.source || readText(h)!=before.header)
        throw std::runtime_error("field_item_records.c / .h changed externally");
    if (header!=before.header) writeText(h,header);
    try {
        writeText(c,source);
        if (readText(c)!=source || readText(h)!=header) throw std::runtime_error("field_item_records verification failed");
    } catch (...) {
        if (readText(h)==header && header!=before.header) writeText(h,before.header);
        if (readText(c)==source) writeText(c,before.source);
        throw;
    }
}
