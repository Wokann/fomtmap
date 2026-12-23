#include "scheduleroute.h"
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <stdexcept>

namespace {
const QStringList directions{"FACING_DOWN","FACING_UP","FACING_LEFT","FACING_RIGHT"};
void require(bool ok,const QString &site)
{
    if (!ok) throw std::runtime_error(("Invalid NPC data: "+site).toStdString());
}
QByteArray readFile(const QString &path)
{
    QFile f(path);
    if (QFileInfo(path).canonicalFilePath()!=path || !f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}
void commit(const QString &file,const QByteArray &before,const QByteArray &after)
{
    QSaveFile out(file);
    require(!after.isEmpty() && out.open(QIODevice::WriteOnly) && out.write(after)==after.size() &&
            readFile(file)==before && out.commit() && readFile(file)==after,file);
}
QJsonObject document(const QByteArray &data,const QString &file)
{
    const auto doc=QJsonDocument::fromJson(data);
    require(doc.isObject(),file);
    // All keys and strings are identifiers. Compare member counts before Qt collapses duplicate IDs.
    static const QRegularExpression key(R"re("[^"\\]*"\s*:)re");
    const auto text=QString::fromUtf8(data);
    require(!text.contains('\\') && text.count(key)==QString::fromUtf8(doc.toJson(QJsonDocument::Compact)).count(key),
            file+" duplicate or escaped key");
    return doc.object();
}
QJsonArray numbered(QJsonValue value,const QString &site,bool empty=false)
{
    auto obj=value.toObject();
    require(value.isObject() && (empty || !obj.isEmpty()) && obj.size()<=65535,site);
    QJsonArray rows;
    for (int i=0;i<obj.size();++i) {
        auto row=obj.value(QString::number(i));
        require(!row.isUndefined(),site+" missing "+QString::number(i));
        rows.append(row);
    }
    return rows;
}
int number(QJsonValue value,int low,int high,const QString &site)
{
    const int n=value.toInt(low-1);
    require(n>=low && n<=high,site);
    return n;
}
int direction(QJsonValue value,const QString &site)
{
    int i=directions.indexOf(value.toString());
    require(i>=0,site+" facing");
    return i;
}
// Locate a direct child in an already validated document, retaining original whitespace and ordering.
struct Span { int at,length; };
Span field(const QByteArray &data,QStringList keys)
{
    int start=0,end=data.size();
    for (const auto &key:keys) {
        int depth=0;
        bool found=false;
        for (int i=start;i<end;++i) {
            if (data[i]=='{' || data[i]=='[') ++depth;
            else if (data[i]=='}' || data[i]==']') --depth;
            else if (data[i]=='"') {
                const int j=data.indexOf('"',i+1);
                require(j>i,key);
                if (depth==1 && data.mid(i+1,j-i-1)==key.toUtf8()) {
                    int k=j+1;
                    while (k<end && isspace(uchar(data[k]))) ++k;
                    if (k<end && data[k]==':') {
                        ++k;
                        while (k<end && isspace(uchar(data[k]))) ++k;
                        start=k;
                        int nesting=0;
                        for (;k<end;++k) {
                            if (data[k]=='[' || data[k]=='{') ++nesting;
                            else if (data[k]==']' || data[k]=='}') --nesting;
                            if (nesting<0 || (!nesting && data[k]==',')) break;
                        }
                        end=k;
                        while (end>start && isspace(uchar(data[end-1]))) --end;
                        found=true;
                        break;
                    }
                }
                i=j;
            }
        }
        require(found,key);
    }
    return {start,end-start};
}
void replace(QByteArray &data,QStringList keys,QByteArray value)
{
    auto span=field(data,keys);
    data.replace(span.at,span.length,value);
}
}

QMap<QString,NpcSchedule> NpcSchedule::read(const QString &root,const QString &region,const QStringList &regions)
{
    QMap<QString,NpcSchedule> result;
    QDir dir(root+"/data/npcs");
    if (!dir.exists()) return result;
    require(dir.canonicalPath()==dir.absolutePath(),dir.path());
    QMap<QString,int> maps;
    const auto constants=QString::fromUtf8(readFile(root+"/include/constants/maps.h"));
    const QRegularExpression pattern(R"((?m)^\s*(MAP_\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+))");
    for (auto it=pattern.globalMatch(constants);it.hasNext();) {
        auto m=it.next();
        maps.insert(m.captured(1),m.captured(2).toInt(nullptr,0));
    }
    QSet<QString> symbols;
    for (const auto &name:dir.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
        NpcSchedule npc;
        npc.folder=dir.filePath(name);
        const auto single=npc.folder+"/schedule.json";
        npc.merged=QFileInfo::exists(single);
        const auto file=npc.merged?single:npc.folder+"/schedules.json";
        const auto paths=npc.merged?single:npc.folder+"/paths.json";
        if (!QFileInfo::exists(file) && !QFileInfo::exists(paths)) continue;
        npc.region=region;
        npc.regions=regions;
        npc.maps=maps;
        npc.schedules=readFile(file);
        npc.geometry=npc.merged?npc.schedules:readFile(paths);
        npc.parse();
        require(!symbols.contains(npc.symbol),file+" "+npc.symbol);
        symbols.insert(npc.symbol);
        result.insert(name,npc);
    }
    return result;
}

void NpcSchedule::parse()
{
    const auto file=folder+(merged?"/schedule.json":"/schedules.json");
    const auto source=merged?file:folder+"/paths.json";
    const auto doc=document(schedules,file);
    const auto records=numbered((merged?doc:document(geometry,source))["paths"],source);
    const auto plan=numbered(doc["schedules"],file);
    symbol=doc["symbol"].toString();
    selector=doc["selector"].toString();
    static const QRegularExpression identifier(R"(^[a-zA-Z_]\w*\z)");
    require(identifier.match(symbol).hasMatch() && identifier.match(selector).hasMatch(),file);
    require(doc["choices"].toObject().size()<=256,file+" choices");
    paths.clear();
    choices.clear();
    tables.clear();
    for (const auto &v:numbered(doc["choices"],file+" choices"))
        choices<<(v.isNull()?QStringLiteral("-"):QString::number(number(v,0,plan.size()-1,file+" choices")));
    for (int i=0;i<records.size();++i) {
        auto obj=records.at(i).toObject();
        auto site=source+" #"+QString::number(i);
        Path p;
        p.map=obj["map"].toString();
        require(maps.contains(p.map) && maps.value(p.map)<1024,site+" "+p.map);
        p.facing=direction(obj["facing"],site);
        auto &r=p.route;
        r.file=source;
        r.scheduleFile=file;
        r.scheduleBytes=schedules;
        r.original=geometry;
        r.payloadIndex=i;
        const auto start=obj["startPixels"].toArray();
        require(start.size()==2,site);
        r.start={number(start.at(0),-32768,32767,site),number(start.at(1),-32768,32767,site)};
        r.speed=obj["movement"]=="speed";
        require(r.speed || obj["movement"]=="timed",site);
        int last=0;
        for (const auto &v:numbered(obj["points"],site+" points",true)) {
            auto pt=v.toObject();
            require(pt["axis"]=="x" || pt["axis"]=="y",site);
            int coord=number(pt["coordinate"],-32768,32767,site);
            int param=number(pt[r.speed?"speed":"instant"],r.speed?0:last+1,65535,site);
            int wait=r.speed?number(pt["waitFrames"],0,65535,site):0;
            int face=r.speed?direction(pt["facing"],site):0;
            require(pt.size()==(r.speed?5:3),site+" point fields");
            r.steps.append({coord,param,wait,face,pt["axis"]=="y"});
            last=param;
        }
        r.initialCount=r.steps.size();
        require(r.initialCount<=255,site+" points");
        paths.append(p);
    }
    for (int i=0;i<plan.size();++i) {
        QVector<Entry> table;
        auto site=file+" #"+QString::number(i);
        QMap<QString,int> last;
        for (const auto &v:numbered(plan.at(i),site)) {
            const auto obj=v.toObject();
            const int id=number(obj["path"],0,paths.size()-1,site+" path");
            const auto minute=obj["minute"];
            auto variants=minute.toObject();
            auto codes=regions;
            for (const auto &key:variants.keys()) if (!codes.contains(key)) codes<<key;
            Entry row{-1,id,{}};
            for (const auto &code:codes) {
                auto value=minute.isObject()?variants.value(code):minute;
                const auto key=value.isString()?value.toString():code;
                if (minute.isObject()) value=variants.value(key);
                const int n=number(value,last.value(code,-1)+1,1439,site+" minute "+code);
                last.insert(code,n);
                if (code==region) row={n,id,minute.isObject()?key:QString()};
            }
            require(row.minute>=0,site);
            paths[id].route.references<<QString("%1[%2]").arg(i).arg(table.size());
            table.append(row);
        }
        require(table.size()<=255,site+" entries");
        tables.append(table);
    }
}

void NpcSchedule::change(int table,int entry,int minute,int path) const
{
    const auto file=folder+(merged?"/schedule.json":"/schedules.json");
    require(table>=0 && table<tables.size() && entry>=0 && entry<tables.at(table).size(),file);
    const auto &row=tables.at(table).at(entry);
    auto next=*this;
    const QStringList keys{"schedules",QString::number(table),QString::number(entry)};
    auto time=keys+QStringList{"minute"};
    if (!row.region.isEmpty()) time<<row.region;
    replace(next.schedules,time,QByteArray::number(minute));
    replace(next.schedules,keys+QStringList{"path"},QByteArray::number(path));
    if (merged) next.geometry=next.schedules;
    next.parse();
    if (!merged) require(readFile(folder+"/paths.json")==geometry,file+" changed paths");
    commit(file,schedules,next.schedules);
}

void NpcSchedule::modify(Action action,int table,int entry,int path,int minute,QString map,
                         QPoint start,bool speed,int facing) const
{
    const auto file=folder+"/schedule.json";
    require(merged,file);
    auto next=*this;
    auto &data=next.schedules;
    const auto nl=data.contains("\r\n")?QByteArray("\r\n"):QByteArray("\n");
    auto id=[](int n){return QString::number(n);};
    // Preserve the original values, including regional aliases. Only renumber children of this object.
    auto splice=[&](QStringList keys,int count,int at,QByteArray value={}){
        const bool remove=value.isEmpty();
        require(at>=0 && at<=(remove?count-1:count) && (!remove || count>1),file+" "+keys.join('/'));
        const QByteArray indent(keys.size()*4,' ');
        QByteArray out="{";
        int n=0;
        auto append=[&](QByteArray body){
            if (n) out+=",";
            out+=nl+indent+"    \""+QByteArray::number(n++)+"\": "+body;
        };
        for (int i=0;i<=count;++i) {
            if (i==at && !remove) append(value);
            if (i==count || (remove && i==at)) continue;
            const auto s=field(data,keys+QStringList{id(i)});
            append(data.mid(s.at,s.length));
        }
        replace(data,keys,out+nl+indent+"}");
    };
    const bool validTable=table>=0 && table<tables.size();
    const auto row="{ \"minute\": "+QByteArray::number(minute)+", \"path\": "+QByteArray::number(path)+" }";
    switch (action) {
    case Bind:
        require(entry>=0 && entry<choices.size() && (table==-1 || validTable),file+" choices");
        replace(data,{"choices",id(entry)},table==-1?QByteArray("null"):QByteArray::number(table));
        break;
    case AddTable:
        splice({"schedules"},tables.size(),tables.size(),"{"+nl+"            \"0\": "+row+nl+"        }");
        break;
    case DeleteTable:
        require(validTable && !choices.contains(id(table)),file+" choices → "+id(table));
        for (int i=0;i<choices.size();++i)
            if (choices.at(i).toInt()>table)
                replace(data,{"choices",id(i)},QByteArray::number(choices.at(i).toInt()-1));
        splice({"schedules"},tables.size(),table);
        break;
    case AddEntry:
    case DeleteEntry: {
        require(validTable,file);
        const auto &rows=tables.at(table);
        if (action==AddEntry) {
            entry=0;
            while (entry<rows.size() && rows.at(entry).minute<minute) ++entry;
        }
        splice({"schedules",id(table)},rows.size(),entry,action==AddEntry?row:QByteArray());
        break;
    }
    case AddPath: {
        require(maps.contains(map) && facing>=0 && facing<directions.size(),file+" map / facing");
        const auto pad=nl+"            ";
        const auto body="{"+pad+"\"map\": \""+map.toLatin1()+"\","+pad+"\"startPixels\": ["+
            QByteArray::number(start.x())+", "+QByteArray::number(start.y())+"],"+pad+
            "\"facing\": \""+directions.at(facing).toLatin1()+"\","+pad+
            "\"movement\": \""+(speed?"speed":"timed")+"\","+pad+"\"points\": {}"+nl+"        }";
        splice({"paths"},paths.size(),paths.size(),body);
        break;
    }
    case DeletePath:
        require(path>=0 && path<paths.size() && paths.at(path).route.references.isEmpty(),
                file+" schedules → "+id(path));
        for (int i=0;i<tables.size();++i)
            for (int j=0;j<tables.at(i).size();++j)
                if (tables.at(i).at(j).path>path)
                    replace(data,{"schedules",id(i),id(j),"path"},QByteArray::number(tables.at(i).at(j).path-1));
        splice({"paths"},paths.size(),path);
        break;
    }
    next.geometry=data;
    next.parse();
    commit(file,schedules,data);
}

bool ScheduleRoute::current() const
{
    return json() && readFile(file)==original && readFile(scheduleFile)==scheduleBytes;
}

QByteArray ScheduleRoute::revisedJson() const
{
    auto next=original;
    const QStringList keys{"paths",QString::number(payloadIndex)};
    const auto obj=QJsonDocument::fromJson(original).object()["paths"].toObject()[keys.last()].toObject();
    const auto startPixels=obj["startPixels"].toArray();
    if (startPixels.at(0).toInt()!=start.x() || startPixels.at(1).toInt()!=start.y())
        replace(next,keys+QStringList{"startPixels"},"["+QByteArray::number(start.x())+", "+QByteArray::number(start.y())+"]");
    const auto points=obj["points"].toObject();
    const auto nl=original.contains("\r\n")?QByteArray("\r\n"):QByteArray("\n");
    QByteArray body="{";
    for (int i=0;i<steps.size();++i) {
        const auto &s=steps.at(i);
        QString id=QString::number(i);
        auto old=points[id].toObject();
        const QString axis=s.vertical?"y":"x";
        const auto fields=keys+QStringList{"points",id};
        if (steps.size()==initialCount) {
            if (old["axis"]!=axis) replace(next,fields+QStringList{"axis"},"\""+axis.toLatin1()+"\"");
            auto update=[&](QString key,int n){
                if (old[key].toInt()!=n) replace(next,fields+QStringList{key},QByteArray::number(n));
            };
            update("coordinate",s.coord);
            update(speed?"speed":"instant",s.parameter);
            if (speed) {
                update("waitFrames",s.wait);
                if (old["facing"]!=directions[s.facing])
                    replace(next,fields+QStringList{"facing"},"\""+directions[s.facing].toLatin1()+"\"");
            }
            continue;
        }
        if (i) body+=",";
        body+=nl+"                \""+id.toLatin1()+"\": { \"axis\": \""+axis.toLatin1()+"\", \"coordinate\": "+QByteArray::number(s.coord);
        body+=(speed?", \"speed\": ":", \"instant\": ")+QByteArray::number(s.parameter);
        if (speed) body+=", \"waitFrames\": "+QByteArray::number(s.wait)+", \"facing\": \""+directions[s.facing].toLatin1()+"\"";
        body+=" }";
    }
    if (steps.size()!=initialCount) {
        if (!steps.isEmpty()) body+=nl+"            ";
        replace(next,keys+QStringList{"points"},body+"}");
    }
    return next;
}

QString ScheduleRoute::jsonPreview(int node,int &highlight) const
{
    const auto next=revisedJson();
    const QStringList keys{"paths",QString::number(payloadIndex)};
    const auto path=field(next,keys);
    highlight=0;
    if (node>0 && node<=steps.size()) {
        const auto point=field(next,keys+QStringList{"points",QString::number(node-1)});
        highlight=next.mid(path.at,point.at-path.at).count('\n');
    }
    return "\""+keys.last()+"\": "+QString::fromUtf8(next.mid(path.at,path.length));
}

bool ScheduleRoute::saveJson() const
{
    if (!current()) return false;
    try {
        const auto next=revisedJson();
        const auto obj=document(next,file)["paths"].toObject()[QString::number(payloadIndex)].toObject();
        require(obj["points"].toObject().size()==steps.size(),file);
        commit(file,original,next);
        return true;
    } catch (const std::exception &) { return false; }
}
