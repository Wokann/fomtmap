#include "fieldtable.h"
#include <QDir>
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
    table.parse();
    return table;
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
    if (!kind.isEmpty() && (!kinds(map,season).contains(kind) || !QRect({},bounds).contains(rect)))
        return "Invalid item position or season";
    for (const auto &row:rows) {
        if (row.season==season) {
            ++n;
            last=&row;
            if (!adding && row.slot==slot && row.map==map && (kind.isEmpty() || kind==row.kind)) target=&row;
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
    if (adding && season!=4 && !types.contains(kind) && types.size()>=(map=="MAP_NORTH_SIDE_TOWN"?3:6))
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
    if (source==before.source && header==before.header) return;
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
