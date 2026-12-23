#include "mapextras.h"
#include "jsonfields.h"
#include <QDir>
#include <QSaveFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QtEndian>

namespace {
void check(bool ok,QString key)
{
    if (!ok) throw std::runtime_error(("Map data: "+key).toStdString());
}
QByteArray encoded(QJsonValue v)
{
    auto data=QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return data.mid(1,data.size()-2).replace(",",", ");
}
}

QByteArray MapExtras::read(QString root,QString path)
{
    QFile f(root+"/"+path);
    check(!path.contains('\\') && !path.contains(':') && QFileInfo(f).canonicalFilePath()==root+"/"+path &&
          f.open(QIODevice::ReadOnly),path);
    return f.readAll();
}
void MapExtras::write(QString root,QString path,QByteArray old,QByteArray next)
{
    check(read(root,path)==old,"Changed on disk: "+path);
    QSaveFile out(root+"/"+path);
    check(out.open(QIODevice::WriteOnly) && out.write(next)==next.size() && out.commit(),path);
}
MapExtras::MapExtras(const Project &p,QString relative):root(p.root),file(relative),bytes(read(root,file))
{
    doc=QJsonDocument::fromJson(bytes).object();
    check(!doc.isEmpty(),file);
}
void MapExtras::save(QStringList keys,QJsonValue value)
{
    auto next=bytes;
    JsonFields::replace(next,keys,encoded(value));
    const auto updated=QJsonDocument::fromJson(next).object();
    QJsonValue actual=updated;
    for (auto key:keys) actual=actual[key];
    check(actual==value,file);
    write(root,file,bytes,next);
    bytes=next;
    doc=updated;
}
void MapExtras::relocate(const Layout &map,QVector<QPoint> points)
{
    check(!points.isEmpty(),file);
    QByteArray nl=bytes.contains("\r\n")?"\r\n":"\n",out="{";
    int i=0;
    for (auto pt:points) {
        check(QRect(0,0,map.width*8,map.height*8).contains(pt),file);
        if (i) out+=",";
        out+=nl+"        \""+QByteArray::number(i++)+"\": "+encoded(QJsonArray{pt.x(),pt.y()});
    }
    auto next=bytes;
    JsonFields::replace(next,{"MAP_DATA_"+map.name.toUpper()},out+nl+"    }");
    write(root,file,bytes,next);
    bytes=next;
    doc=QJsonDocument::fromJson(bytes).object();
}
void MapExtras::animation(QString symbol,int tile,int duration)
{
    check(tile>=0 && tile<1024 && duration>=1 && duration<=255,symbol);
    auto next=bytes;
    JsonFields::replace(next,{symbol,"destinationTile"},QByteArray::number(tile));
    JsonFields::replace(next,{symbol,"frameDuration"},QByteArray::number(duration));
    write(root,file,bytes,next);
    bytes=next;
    doc=QJsonDocument::fromJson(bytes).object();
}
FrameStream::FrameStream(const Project &p,QString symbol)
{
    QString text=QString::fromUtf8(MapExtras::read(p.root,"graphics/maps/tile_patch_frames.h"));
    auto macro=QRegularExpression("DECLARE_TILE_PATCH_FRAMES\\(\\s*"+QRegularExpression::escape(symbol)+"\\s*,\\s*(\\w+)").match(text);
    check(macro.hasMatch(),symbol);
    auto start=text.indexOf("#define "+macro.captured(1)+" ");
    check(start>=0 && start<macro.capturedStart(),symbol);
    QRegularExpression image(R"xx("([^"]+)\.4bpp")xx");
    QByteArray stream;
    for (auto it=image.globalMatch(text.mid(start,macro.capturedStart()-start));it.hasNext();) {
        const auto path=p.mapSources.authored(p.root,it.next().captured(1)+".bmp");
        auto bmp=QImage::fromData(MapExtras::read(p.root,path),"BMP");
        check(bmp.format()==QImage::Format_Indexed8 && !(bmp.width()%8 || bmp.height()%8),path);
        if (!tiles) tiles=bmp.width()*bmp.height()/64;
        for (int y=0;y<bmp.height();y+=8) for (int x=0;x<bmp.width();x+=8)
            for (int i=0;i<8;++i) stream.append(reinterpret_cast<const char*>(bmp.constScanLine(y+i)+x),8);
    }
    check(tiles && stream.size()%(64*tiles)==0,symbol);
    for (int i=0;i<stream.size();i+=64*tiles) frames.append(stream.mid(i,64*tiles));
}
QImage FrameStream::preview(Project p,int start,int frame,int palette) const
{
    check(start>=0 && start+tiles<=1024 && frame>=0 && frame<frames.size(),"tile");
    const int columns=p.sheet.width()/8;
    check(columns>0,"layout");
    const int rows=(start+tiles+columns-1)/columns;
    if (rows*8>p.sheet.height()) p.sheet=p.sheet.copy(0,0,p.sheet.width(),rows*8);
    for (int i=0;i<tiles;++i) for (int y=0;y<8;++y)
        memcpy(p.sheet.scanLine((start+i)/columns*8+y)+(start+i)%columns*8,
               frames.at(frame).constData()+i*64+y*8,8);
    return p.render(palette);
}

MiniMap::MiniMap(const Project &p,bool farm,int season,QMap<QString,int> options):root(p.root)
{
    const bool winter=season==3;
    const QString prefix=farm?(winter?"gFarmMapWinter":"gFarmMap"):(winter?"gTownMapWinter":"gTownMapNonWinter");
    const auto &sources=p.mapSources;
    auto path=[&](QString symbol){
        QString file=sources.graphics.value(symbol).payload;
        if (file.isEmpty()) {
            auto m=QRegularExpression("\\b"+QRegularExpression::escape(symbol)+R"xx(\s*\[\]\s*(?:ALIGN\(\d+\)\s*)?=\s*INCBIN_U16\(\s*"([^"]+)")xx").match(sources.sceneTiles);
            file=m.captured(1);
        }
        check(!file.isEmpty(),symbol);
        if (file.endsWith(".lz")) file.chop(3);
        return sources.authored(root,file.replace(".4bpp",".bmp").replace(".gbapal",".pal"));
    };
    tiles=QImage::fromData(MapExtras::read(root,path(prefix+(farm?"BackgroundTilesLz":"Tiles"))),"BMP");
    check(tiles.format()==QImage::Format_Indexed8 && tiles.width()%8==0 && tiles.height()%8==0,prefix);
    const auto pal=MapExtras::read(root,path(prefix+(farm?"BackgroundPalette":"Palette"))).simplified().split(' ');
    if (!farm) colors.resize(16);
    check(pal.size()>=3 && pal[0]=="JASC-PAL" && pal.size()==3+pal[2].toInt()*3,prefix);
    for (int i=3;i<pal.size();i+=3) colors.append(qRgb(pal[i].toInt(),pal[i+1].toInt(),pal[i+2].toInt()));
    size=farm?QSize(64,44):QSize(30,13);
    auto add=[&](QString symbol,int plane,QRect rect){
        const auto file=path(symbol);
        auto bytes=MapExtras::read(root,file);
        check(rect.isValid() && QRect(QPoint(),size).contains(rect) && bytes.size()>=2*rect.width()*rect.height(),symbol);
        layers.append(Layer{symbol,file,rect,bytes,plane});
    };
    QRect full({},size);
    if (farm) {
        for (int i=0;i<3;++i) add(prefix+"Bg"+QString::number(3-i)+"TilemapLz",i,full);
        auto buildings=MapExtras(p,"data/maps/farm/farm_map.json").doc["buildings"].toObject();
        for (auto key:buildings.keys()) {
            auto entry=buildings[key][QString::number(options.value(key))];
            auto origin=entry["originTiles"],dims=entry["sizeTiles"];
            add(entry[winter?"winter":"normal"].toString(),1,{origin[0].toInt(),origin[1].toInt(),dims[0].toInt(),dims[1].toInt()});
        }
    } else {
        add(prefix+"BaseTilemap",0,full);
        add(prefix+"OverlayTilemap",1,full);
        if (season==0 || season==2) add(season?"gTownMapFallTilemapPatch":"gTownMapSpringTilemapPatch",0,{10,10,5,3});
        if (season==1) add("gTownMapSummerTilemapPatch",1,{24,7,3,2});
        auto cottage=[&](QString name,QRect rect){
            if (options.value(name)) add("gTownMap"+name+(winter?"Winter":"")+"Tilemap",1,rect);
        };
        cottage("MountainCottage",{0,5,3,2});
        cottage("TownCottage",{14,5,2,2});
        cottage("SeasideCottage",{27,6,3,3});
    }
}
int MiniMap::Layer::cell(QPoint tile) const
{
    if (!rect.contains(tile)) return -1;
    tile-=rect.topLeft();
    return qFromLittleEndian<quint16>(bytes.constData()+2*(tile.y()*rect.width()+tile.x()));
}
QImage MiniMap::render() const
{
    QImage image(size*8,QImage::Format_RGB32);
    image.fill(Qt::black);
    const int cols=tiles.width()/8;
    for (int z=0;z<3;++z) for (int y=0;y<size.height();++y) for (int x=0;x<size.width();++x) {
        int value=-1;
        for (const auto &l:layers) if (l.plane==z && l.rect.contains({x,y})) value=l.cell({x,y});
        if (value<0) continue;
        int id=value&1023;
        if (id>=cols*(tiles.height()/8)) continue;
        for (int j=0;j<8;++j) for (int i=0;i<8;++i) {
            int nibble=tiles.pixelIndex(id%cols*8+((value&1024)?7-i:i),id/cols*8+((value&2048)?7-j:j))&15;
            if (nibble) image.setPixel(8*x+i,8*y+j,colors.value((value>>12)*16+nibble));
        }
    }
    return image;
}
void MiniMap::set(int layer,QPoint tile,int value)
{
    check(layer>=0 && layer<layers.size() && value>=0 && value<=65535,"tile");
    auto &l=layers[layer];
    check(l.rect.contains(tile),l.symbol);
    tile-=l.rect.topLeft();
    auto next=l.bytes;
    qToLittleEndian<quint16>(value,next.data()+2*(tile.y()*l.rect.width()+tile.x()));
    MapExtras::write(root,l.file,l.bytes,next);
    l.bytes=next;
}
