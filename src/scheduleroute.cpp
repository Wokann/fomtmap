#include "scheduleroute.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QLineF>
#include "regexanchor.h"
#include <QSaveFile>

bool ScheduleRoute::load(const QString &fileName,int index,const QByteArray &digest,const QPolygon &expected)
{
    *this={};
    file=fileName;
    payloadIndex=index;
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly)) return false;
    original=input.readAll();
    if (QCryptographicHash::hash(original,QCryptographicHash::Sha256)!=digest) return false;
    const auto body=QString::fromLatin1(original);
    const QRegularExpression section(R"(//\s*payload_storage\s*\{([\s\S]*?)\n\s*\},)");
    const auto table=section.match(body);
    if (!table.hasMatch() || index<0) return false;
    const QRegularExpression payload(R"(\s*\{\s*(?:(\w+\.points_(\d+)),\s*ARRAY_COUNT\(\1\)|nullptr,\s*0),\s*(-?\d+),\s*(-?\d+),\s*\d+,\s*\d+,\s*(true|false|[01])\s*\},)");
    QRegularExpressionMatch selected;
    int offset=table.capturedStart(1);
    for (int row=0;row<=index;++row) {
        selected=payload.match(body,offset,QRegularExpression::NormalMatch,anchorAtOffset);
        if (!selected.hasMatch() || selected.capturedEnd()>table.capturedEnd(1)) return false;
        offset=selected.capturedEnd();
    }
    rowBegin=body.indexOf('{',selected.capturedStart());
    rowEnd=selected.capturedEnd();
    coordOffset=selected.capturedStart(3)-rowBegin;
    coordLength=selected.capturedEnd(4)-selected.capturedStart(3);
    start={selected.captured(3).toInt(),selected.captured(4).toInt()};
    numericFlags=selected.captured(5).size()==1;
    speed=selected.captured(5)=="true" || selected.captured(5)=="1";
    pointsBegin=table.capturedEnd();
    pointName="points_"+QByteArray::number(index);
    const QString points=selected.captured(1);
    if (!points.isEmpty()) {
        const auto id=selected.captured(2);
        const QRegularExpression block("//\\s*points_"+id+R"(\s*\{([\s\S]*?)\n\s*\},)");
        const auto list=block.match(body);
        if (!list.hasMatch() || block.match(body,list.capturedEnd()).hasMatch()) return false;
        pointName="points_"+id.toLatin1();
        pointsBegin=list.capturedStart(1);
        const QRegularExpression point(speed?
            R"(\s*\{\s*(-?\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(true|false|[01])\s*\},)":
            R"(\s*\{\s*(\d+),\s*(-?\d+),\s*(true|false|[01])\s*\},)");
        offset=list.capturedStart(1);
        while (offset<list.capturedEnd(1)) {
            while (offset<list.capturedEnd(1) && body.at(offset).isSpace()) ++offset;
            if (offset==list.capturedEnd(1)) break;
            auto step=point.match(body,offset,QRegularExpression::NormalMatch,anchorAtOffset);
            if (!step.hasMatch() || step.capturedEnd()>list.capturedEnd(1)) return false;
            const auto axis=step.captured(speed?5:3);
            const bool vertical=axis=="true" || axis=="1";
            steps.append(Step{step.captured(speed?1:2).toInt(),step.captured(speed?2:1).toInt(),
                speed?step.captured(3).toInt():0,speed?step.captured(4).toInt():0,vertical});
            offset=step.capturedEnd();
            pointsEnd=offset;
        }
        if (steps.isEmpty() || pointsBegin<rowEnd) return false;
        if (steps.size()>255) return false;
        if (pointsEnd<=pointsBegin) return false;
    }
    const QRegularExpression entries(R"(//\s*(entries_\d+)\s*\{([\s\S]*?)\n\s*\},)");
    const QRegularExpression ref("\\.payload_storage\\["+QString::number(index)+"\\]");
    for (auto iter=entries.globalMatch(body);iter.hasNext();) {
        const auto entry=iter.next();
        if (!ref.match(entry.captured(2)).hasMatch()) continue;
        references<<entry.captured(1);
        const QRegularExpression row(R"(\{\s*(0x[\da-fA-F]+|\d+),\s*&\w+\.payload_storage\[)" +
            QString::number(index)+R"(\]\s*\},?)");
        for (auto items=row.globalMatch(entry.captured(2));items.hasNext();) {
            const auto match=items.next();
            const int line=1+body.left(entry.capturedStart(2)+match.capturedStart()).count('\n');
            entrySources[match.captured(1).toInt(nullptr,0)]<<
                QString("L%1  %2").arg(line).arg(entry.captured(1))<<match.captured();
        }
    }
    if (references.isEmpty() || (!points.isEmpty() && table.captured(1).count(points+",")!=1)) return false;
    initialCount=steps.size();
    header=QDir(QFileInfo(file).absolutePath()).absoluteFilePath("../include/"+QFileInfo(file).completeBaseName()+".hh");
    header=QDir::cleanPath(header);
    QFile source(header);
    if (QFileInfo(header).canonicalFilePath()==header && source.open(QIODevice::ReadOnly)) {
        declaration=source.readAll();
        const QString data=QString::fromLatin1(declaration);
        if (initialCount) {
            const auto pattern=QString("PathPoint%1\\s+%2\\s*\\[(\\d+)\\]\\s*;")
                .arg(speed?"B":"A",QString::fromLatin1(pointName));
            QRegularExpression field(pattern);
            const auto match=field.match(data);
            if (match.hasMatch() && match.captured(1).toInt()==initialCount &&
                !field.match(data,match.capturedEnd()).hasMatch()) {
                headerOffset=match.capturedStart(1);
                headerLength=match.capturedLength(1);
            }
        } else {
            const QRegularExpression storage(R"(PathInfo\s+payload_storage\[\d+\]\s*;)");
            const auto match=storage.match(data);
            const auto owner=QRegularExpression(R"(\b(g\w+ScheduleData)\.payload_storage\[)").match(body);
            objectName=owner.captured(1).toLatin1();
            if (match.hasMatch() && !objectName.isEmpty() && !data.contains(QString::fromLatin1(pointName)+"[")
                && !body.contains("// "+QString::fromLatin1(pointName)+"\n"))
                headerOffset=match.capturedEnd();
        }
    }
    return path()==expected && revised()==original;
}

ScheduleRoute ScheduleRoute::forPreview(QPoint origin,bool useSpeed,const QString &body)
{
    ScheduleRoute route;
    route.start=origin;
    route.speed=useSpeed;
    static const QRegularExpression point(R"(\{\s*(-?\d+),\s*(-?\d+),\s*(?:(\d+),\s*(\d+),\s*)?(true|false|[01])\s*\})");
    for (auto it=point.globalMatch(body);it.hasNext();) {
        const auto m=it.next();
        if (useSpeed!=(m.capturedStart(3)>=0)) continue;
        route.steps.append({m.captured(useSpeed?1:2).toInt(),m.captured(useSpeed?2:1).toInt(),
                            m.captured(3).toInt(),m.captured(4).toInt(),m.captured(5)=="true" || m.captured(5)=="1"});
    }
    return route;
}

QPolygon ScheduleRoute::path() const
{
    QPolygon result;
    QPoint position=start;
    result<<position;
    for (const auto &step:steps) {
        if (step.vertical) position.setY(step.coord);
        else position.setX(step.coord);
        result<<position;
    }
    return result;
}

bool ScheduleRoute::controls(int node,bool vertical) const
{
    return node==0 || steps.at(node-1).vertical==vertical;
}

void ScheduleRoute::move(int node,QPoint position)
{
    position.setX(qBound(-32768,position.x(),32767));
    position.setY(qBound(-32768,position.y(),32767));
    if (!node) start=position;
    else steps[node-1].coord=steps.at(node-1).vertical?position.y():position.x();
}

bool ScheduleRoute::insert(int after,QPoint target)
{
    if (!canResize() || after<0 || after>steps.size() || steps.size()>=255) return false;
    const auto from=path().at(after);
    if (from==target) return false;
    const bool vertical=qAbs(target.y()-from.y())>qAbs(target.x()-from.x());
    int parameter=2;
    if (speed) {
        if (after) parameter=steps[after-1].parameter;
    } else {
        const int previous=after?steps[after-1].parameter:0;
        const int next=after<steps.size()?steps[after].parameter:previous+2;
        parameter=previous+qMax(1,(next-previous)/2);
        if (parameter>65535) return false;
        if (parameter>=next) {
            if (steps.last().parameter>=65535) return false;
            for (int index=after;index<steps.size();++index) ++steps[index].parameter;
        }
    }
    steps.insert(after,Step{0,parameter,0,vertical?(target.y()<from.y()?1:0):(target.x()<from.x()?2:3),vertical});
    move(after+1,target);
    return true;
}

bool ScheduleRoute::remove(int node)
{
    if (!canRemove(node)) return false;
    steps.removeAt(node-1);
    return true;
}

void ScheduleRoute::setParameter(int node,int value)
{
    const int minimum=speed?0:node>1?steps[node-2].parameter+1:1;
    const int maximum=speed || node==steps.size()?65535:steps[node].parameter-1;
    if (minimum<=maximum) steps[node-1].parameter=qBound(minimum,value,maximum);
}

void ScheduleRoute::setWait(int node,int frames,int facing)
{
    if (!speed || node<=0 || node>steps.size()) return;
    steps[node-1].wait=qBound(0,frames,65535);
    steps[node-1].facing=qBound(0,facing,3);
}

int ScheduleRoute::travelFrames(int node,int distance) const
{
    if (speed) {
        const int multiplier=qMax(1,parameter(node));
        return (distance*2+multiplier-1)/multiplier;
    }
    return qMax(1,parameter(node)-(node>1?parameter(node-1):0))*25;
}

qint64 ScheduleRoute::duration() const
{
    const auto line=path();
    qint64 frames=0;
    for (int node=1;node<line.size();++node)
        frames+=travelFrames(node,(line[node]-line[node-1]).manhattanLength())+waitFrames(node);
    return frames;
}

ScheduleRoute::Frame ScheduleRoute::frameAt(qint64 current) const
{
    const auto points=path();
    for (int node=1;node<points.size();++node) {
        const QLineF segment(points[node-1],points[node]);
        const int travel=travelFrames(node,qRound(segment.length()));
        const int wait=waitFrames(node);
        if (current>=travel+wait) {
            current-=travel+wait;
            continue;
        }
        if (current>=travel) return {node,waitFacing(node),int(travel+wait-current),true,segment.p2()};
        int facing=segment.dx()==0?(segment.dy()<0?1:0):(segment.dx()<0?2:3);
        return {node,facing,int(travel-current),false,segment.pointAt(double(current)/travel)};
    }
    return {};
}

QString ScheduleRoute::detail(int node) const
{
    if (!node) return "X / Y";
    const auto &step=steps.at(node-1);
    return QString(step.vertical?"Y":"X");
}

QByteArray ScheduleRoute::payloadLine() const
{
    auto row=original.mid(rowBegin,rowEnd-rowBegin);
    row.replace(coordOffset,coordLength,QByteArray::number(start.x())+", "+QByteArray::number(start.y()));
    if (!initialCount && !steps.isEmpty()) {
        auto symbol=objectName+"."+pointName;
        row.replace("nullptr, 0",symbol+", ARRAY_COUNT("+symbol+")");
    }
    return row;
}

QByteArray ScheduleRoute::pointLine(const Step &step) const
{
    const auto coord=QByteArray::number(step.coord);
    const auto parameter=QByteArray::number(step.parameter);
    const auto values=speed?coord+", "+parameter+", "+QByteArray::number(step.wait)+", "+QByteArray::number(step.facing):
        parameter+", "+coord;
    return "{ "+values+", "+(numericFlags?(step.vertical?"1":"0"):(step.vertical?"true":"false"))+" },";
}

QByteArray ScheduleRoute::revised() const
{
    if (json()) return revisedJson();
    auto bytes=original;
    const QByteArray newline=original.contains("\r\n")?"\r\n":"\n";
    QByteArray rows;
    for (const auto &step:steps) rows+=newline+"        "+pointLine(step);
    if (initialCount) bytes.replace(pointsBegin,pointsEnd-pointsBegin,rows);
    else if (!steps.isEmpty()) bytes.insert(pointsBegin,newline+"    // "+pointName+newline+"    {"+rows+newline+"    },");
    bytes.replace(rowBegin,rowEnd-rowBegin,payloadLine());
    return bytes;
}

QString ScheduleRoute::headerName() const { return QFileInfo(header).fileName(); }

QByteArray ScheduleRoute::revisedHeader() const
{
    if (!resized() || !canResize()) return declaration;
    auto bytes=declaration;
    if (initialCount) bytes.replace(headerOffset,headerLength,QByteArray::number(steps.size()));
    else {
        const QByteArray newline=declaration.contains("\r\n")?"\r\n":"\n";
        bytes.insert(headerOffset,newline+"    PathPoint"+(speed?"B ":"A ")+pointName+"["+QByteArray::number(steps.size())+"];");
    }
    return bytes;
}

QString ScheduleRoute::preview(int minute,int node,int &highlight) const
{
    if (json()) return jsonPreview(node,highlight);
    QStringList lines=entrySources.value(minute);
    const int payloadRow=original.left(rowBegin).count('\n')+1;
    if (!lines.isEmpty()) lines<<"";
    lines<<QString("L%1  PathInfo · payload_storage[%2]").arg(payloadRow).arg(payloadIndex);
    highlight=lines.size();
    lines<<QString::fromLatin1(payloadLine());
    if (!steps.isEmpty()) {
        lines<<""<<QString("L%1  PathPoint%2 · %3[%4]").arg(original.left(pointsBegin).count('\n')+(initialCount?2:4))
            .arg(speed?"B":"A",QString::fromLatin1(pointName)).arg(steps.size());
        if (node>0) highlight=lines.size()+node-1;
        for (const auto &step:steps) lines<<QString::fromLatin1(pointLine(step));
    }
    if (resized()) lines<<""<<headerName()<<QString("PathPoint%1 %2[%3];").arg(speed?"B":"A",QString::fromLatin1(pointName)).arg(steps.size());
    return lines.join('\n');
}

bool ScheduleRoute::save()
{
    if (json()) return saveJson();
    auto matches=[](const QString &path,const QByteArray &bytes){
        QFile input(path);
        return QFileInfo(path).canonicalFilePath()==path && input.open(QIODevice::ReadOnly) && input.readAll()==bytes;
    };
    const auto next=revised();
    if (!matches(file,original) || (resized() && (!canResize() || !matches(header,declaration)))) return false;
    QSaveFile output(file);
    if (!output.open(QIODevice::WriteOnly) || output.write(next)!=next.size()) return false;
    const auto nextHeader=revisedHeader();
    if (resized()) {
        QSaveFile fields(header);
        if (!fields.open(QIODevice::WriteOnly) || fields.write(nextHeader)!=nextHeader.size() || !fields.commit()) return false;
    }
    if (!matches(file,original) || !output.commit()) {
        if (resized() && matches(header,nextHeader)) {
            QSaveFile rollback(header);
            if (rollback.open(QIODevice::WriteOnly) && rollback.write(declaration)==declaration.size()) rollback.commit();
        }
        return false;
    }
    return matches(file,next) && (!resized() || matches(header,nextHeader));
}
