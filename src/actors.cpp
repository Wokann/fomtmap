#include "actors.h"
#include "scriptformat.h"

#include <QFile>
#include <QPainter>
#include <QRegularExpression>
#include <QtEndian>

namespace {
QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();
}

QStringList records(const QString &body,const QString &name)
{
    const int start=body.indexOf("."+name+" = {");
    if (start<0) return {};
    const int end=body.indexOf("\n    },",start);
    if (end<0) return {};
    QStringList rows;
    static const QRegularExpression record(R"(\{([^{}]*)\})");
    for (auto iter=record.globalMatch(body.mid(start,end-start));iter.hasNext();)
        rows.append(iter.next().captured(1));
    return rows;
}

QList<int> numbers(const QStringList &table,int index,int count)
{
    const auto fields=table.value(index).split(',');
    if (fields.size()!=count) return {};
    QList<int> values;
    for (const auto &field:fields) {
        bool ok=false;
        int value=field.trimmed().toUShort(&ok,0);
        if (!ok) return {};
        values<<value;
    }
    return values;
}

QSize dimensions(int shape,int size)
{
    static const QSize sizes[3][4]={
        {{8,8},{16,16},{32,32},{64,64}},
        {{16,8},{32,8},{32,16},{64,32}},
        {{8,16},{8,32},{16,32},{32,64}}
    };
    return size>=0 && size<4?sizes[shape][size]:QSize();
}
}

void FieldIcons::load(const QString &root)
{
    for (auto &set:images) set.clear();
    const auto folder=root+"/graphics/archives/object_icons/";
    const auto body=QString::fromUtf8(readFile(folder+"object_icons.c"));
    const auto selections=records(body,"selections");
    const auto groups=records(body,"groups");
    const auto frames=records(body,"frames");
    // The BMP sheets have padded final rows. Use the same tile counts as gbagfx.
    const auto rules=QString::fromUtf8(readFile(root+"/graphics_file_rules.mk"));
    QHash<QString,int> counts;
    const QRegularExpression count(R"(object_icons/(\w+)\.4bpp:\s*GFX_TILE_COUNT\s*:=\s*(\d+))");
    for (auto i=count.globalMatch(rules);i.hasNext();) {
        const auto m=i.next();
        counts[m.captured(1)]=m.captured(2).toInt();
    }
    const auto tall=QRegularExpression(R"(OBJ_ICON_TALL_TILES\s*:=.*addsuffix\s+\.4bpp,([0-9 ]+))")
        .match(rules).captured(1).simplified().split(' ');
    QList<QImage> tiles;
    QVector<QRgb> colors;
    const QRegularExpression sources(R"(archives/object_icons/(\w+)\.(4bpp|gbapal))");
    for (auto i=sources.globalMatch(body);i.hasNext();) {
        const auto m=i.next();
        const auto path=folder+m.captured(1);
        if (m.captured(2)=="4bpp") {
            const QImage sheet(path+".bmp","BMP");
            const int columns=sheet.width()/8, total=columns*(sheet.height()/8);
            const int n=counts.value(m.captured(1),total);
            if (sheet.format()!=QImage::Format_Indexed8 || !columns || n<=0 || n>total) return;
            // gbagfx traverses each 2x2 or 2x4 metatile before moving right.
            const int h=tall.contains(m.captured(1).right(2))?4:2;
            if (columns%2 || sheet.height()%(8*h)) return;
            for (int j=0;j<n;++j) {
                const int block=j/(2*h);
                const int x=block%(columns/2)*2+j%2;
                const int y=block/(columns/2)*h+j/2%h;
                tiles.append(sheet.copy(x*8,y*8,8,8));
            }
        } else {
            const auto data=readFile(path+".pal").simplified().split(' ');
            if (data.value(0)!="JASC-PAL" || data.size()!=3+3*data.value(2).toInt()) return;
            for (int j=3;j<data.size();j+=3) colors<<qRgb(data[j].toInt(),data[j+1].toInt(),data[j+2].toInt());
        }
    }
    auto groupFor=[&](int index){
        const auto sel=numbers(selections,index,2);
        const auto frame=numbers(frames,sel.value(1,-1),2);
        return numbers(groups,frame.value(0,-1),8);
    };
    const auto data=QString::fromUtf8(readFile(root+"/src/saved_map_graphics.cc"));
    const QRegularExpression pair(R"(FIELD_ITEM_(\w+)\s*\*/\s*\{\s*(\w+),\s*(\w+)\s*\})");
    for (auto i=pair.globalMatch(data);i.hasNext();) {
        const auto m=i.next();
        const auto day=groupFor(m.captured(2).toInt(nullptr,0));
        if (day.value(2)<4 || day.value(3)+4>tiles.size()) continue;
        for (int p=0;p<2;++p) {
            const auto group=groupFor(m.captured(2+p).toInt(nullptr,0));
            const int base=group.value(5)*16;
            if (!group.value(4) || base+16>colors.size()) continue;
            QImage icon(16,16,QImage::Format_Indexed8);
            icon.setColorTable(colors.mid(base,16));
            icon.setColor(0,0);
            for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
                const auto &tile=tiles.at(day.at(3)+2*(y/8)+x/8);
                const int index=tile.constScanLine(y%8)[x%8]&15;
                icon.setPixel(x,y,index);
            }
            images[p].insert(m.captured(1),icon);
        }
    }
}

void Actors::load(const QString &root)
{
    scripts.clear();
    frames.clear();
    walking.clear();
    const auto entity=QString::fromUtf8(readFile(root+"/src/npc_entity.cc"));
    const auto constants=QString::fromUtf8(readFile(ScriptFormat::constants(root,"animations")));
    QHash<QString,int> idle,walk;
    const QRegularExpression actor(R"(&g(\w+)ScheduleData\.descriptor,\s*(\w+),\s*(\w+),\s*(EventScript_\w+))");
    for (auto iter=actor.globalMatch(entity);iter.hasNext();) {
        const auto match=iter.next();
        const auto name=match.captured(1).toLower();
        scripts[name]=match.captured(4);
        for (int capture:{2,3}) {
            bool ok=false;
            int index=match.captured(capture).toInt(&ok,0);
            if (!ok) {
                const QRegularExpression alias("\\b"+match.captured(capture)+R"(\s*=\s*(\w+))");
                index=alias.match(constants).captured(1).toInt(&ok,0);
            }
            if (ok) (capture==2?idle:walk)[name]=index;
        }
    }
    const QString folder=root+"/graphics/archives/actors/";
    const auto body=QString::fromUtf8(readFile(folder+"actors.c"));
    if (body.isEmpty()) return;
    const auto selections=records(body,"selections");
    const auto groups=records(body,"groups");
    const auto sprites=records(body,"sprites");
    const auto animation=records(body,"frames");
    QVector<QImage> sheets;
    QVector<QPair<int,int>> tiles;
    QVector<QRgb> colors;
    const QRegularExpression sources(R"(archives/actors/(\w+)\.(4bpp|gbapal))");
    for (auto iter=sources.globalMatch(body);iter.hasNext();) {
        const auto file=iter.next();
        const auto path=folder+file.captured(1);
        if (file.captured(2)=="4bpp") {
            const auto order=readFile(path+".map");
            if (order.isEmpty() || order.size()%2) return;
            const int sheet=sheets.size();
            sheets.append(QImage(path+".bmp","BMP"));
            for (int offset=0;offset<order.size();offset+=2)
                tiles.append({sheet,qFromLittleEndian<quint16>(order.constData()+offset)});
        } else {
            const auto fields=readFile(path+".pal").simplified().split(' ');
            if (fields.value(0)!="JASC-PAL" || fields.size()!=3+3*fields.value(2).toInt()) return;
            for (int offset=3;offset<fields.size();offset+=3)
                colors<<qRgb(fields[offset].toInt(),fields[offset+1].toInt(),fields[offset+2].toInt());
        }
    }

    auto draw=[&](int index,int phase)->QImage{
        const auto selection=numbers(selections,index,2);
        if (selection.isEmpty() || !selection.first()) return {};
        const auto frame=numbers(animation,selection[1]+phase,2);
        if (frame.isEmpty()) return {};
        const auto group=numbers(groups,frame[0],8);
        if (group.isEmpty() || !group[0] || group[1]+group[0]>sprites.size()) return {};
        QImage result(96,96,QImage::Format_ARGB32);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        for (int part=group[0]-1;part>=0;--part) {
            const auto row=sprites.at(group[1]+part);
            QHash<QString,int> values;
            static const QRegularExpression attr(R"(\.(\w+)\s*=\s*(?:ST_OAM_SIZE_)?(-?\d+))");
            for (auto iter=attr.globalMatch(row);iter.hasNext();) {
                const auto field=iter.next();
                values[field.captured(1)]=field.captured(2).toInt();
            }
            const int shape=row.contains("H_RECTANGLE")?1:row.contains("V_RECTANGLE")?2:0;
            const auto size=dimensions(shape,values.value("size"));
            if (!size.isValid()) return {};
            const int palette=(group[5]+values.value("palette_bank"))*16;
            if (palette<0 || palette+16>colors.size()) return {};
            QImage sprite(size,QImage::Format_ARGB32);
            for (int rowIndex=0;rowIndex<size.height();++rowIndex) {
                for (int col=0;col<size.width();++col) {
                    const int unit=group[3]+values.value("tile_index")+rowIndex/8*(size.width()/8)+col/8;
                    if (unit<0 || unit>=tiles.size()) return {};
                    const auto [sheet,order]=tiles.at(unit);
                    const auto &bitmap=sheets.at(sheet);
                    const int columns=bitmap.width()/8;
                    if (!columns || bitmap.format()!=QImage::Format_Indexed8) return {};
                    const int tile=order&0x3fff;
                    const int left=tile%columns*8+((order&0x4000)?7-col%8:col%8);
                    const int top=tile/columns*8+((order&0x8000)?7-rowIndex%8:rowIndex%8);
                    if (top>=bitmap.height()) return {};
                    const int color=bitmap.constScanLine(top)[left]&15;
                    sprite.setPixel(values.value("horizontal_flip")?size.width()-1-col:col,
                                    values.value("vertical_flip")?size.height()-1-rowIndex:rowIndex,
                                    color?colors[palette+color]:0);
                }
            }
            painter.drawImage(48+values.value("x"),64+values.value("y"),sprite);
        }
        painter.end();
        return result;
    };
    for (auto iter=idle.cbegin();iter!=idle.cend();++iter)
        for (int facing=0;facing<4;++facing)
            frames[iter.key()].append(draw(iter.value()+facing,0));
    for (auto iter=walk.cbegin();iter!=walk.cend();++iter) {
        auto &directions=walking[iter.key()];
        directions.resize(4);
        for (int facing=0;facing<4;++facing) {
            const int index=iter.value()+facing;
            const auto selection=numbers(selections,index,2);
            for (int phase=0;phase<qMin(64,selection.value(0));++phase) {
                const auto image=draw(index,phase);
                if (!image.isNull()) directions[facing].append(image);
            }
        }
    }
}
