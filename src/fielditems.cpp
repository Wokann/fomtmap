#include "editor.h"
#include <QtWidgets>
#include <QtEndian>

namespace {
enum Role { Kind=Qt::UserRole, Area, Season, Slot, Removed, Details };
QRgb tint(QRgb rgb,int season,int weather)
{
    if (!qAlpha(rgb)) return 0;
    const bool rain=weather==1 || weather==2;
    if (!rain && season!=0 && season!=2) return rgb;
    const int weight=rain?11:5;
    auto blend=[weight](int c,int tone){
        const int value=((c>>3)*(32-weight)+tone*weight)>>5;
        return (value<<3)|(value>>2);
    };
    return qRgb(blend(qRed(rgb),rain?14:31),blend(qGreen(rgb),rain?13:season==0?30:12),
                blend(qBlue(rgb),rain?12:season==0?0:21));
}
const QStringList seasons{"Spring","Summer","Fall","Winter","All seasons"};

QString mapAsset(const Project &p,const QString &group,const QString &name)
{
    for (const auto &dir:QStringList{group,"graphics/maps/"}) {
        const auto path=p.root+'/'+p.mapSources.authored(p.root,dir+name);
        if (QFileInfo(path).canonicalFilePath()==path) return path;
    }
    return {};
}

QString seasonalAsset(const Project &p,QString symbol)
{
    auto path=p.mapSources.paletteSources.value(symbol);
    if (path.isEmpty()) {
        const auto payload=p.mapSources.graphics.value(symbol).payload;
        if (!payload.endsWith(".4bpp")) return {};
        path=payload.chopped(5)+".bmp";
    }
    if (!path.startsWith("graphics/") || QDir::cleanPath(path)!=path || path.contains('\\')) return {};
    const auto full=p.root+'/'+p.mapSources.authored(p.root,path);
    return QFileInfo(full).canonicalFilePath()==full?full:QString();
}
}

int Editor::fieldSeason() const
{
    if (date.season>=0) return date.season;
    return project.seasonalLayout(project.map.name,false)!=project.map.name?3:0;
}

QImage Project::fieldTilemap(const QString &kind,QSize size,int palette) const
{
    const auto name=kind.toLower()+"_tilemap.map";
    const auto owner=locationForLayout(map.name).mid(4).toLower();
    auto folder=QFileInfo(mapSources.layoutPaths.value(map.name)).path();
    folder.replace("/layouts/","/scenes/");
    auto path=mapAsset(*this,folder+'/',name);
    if (path.isEmpty()) path=mapAsset(*this,"data/maps/"+owner+"/scenes/",name);
    if (path.isEmpty()) path=mapAsset(*this,"graphics/maps/",map.name+'/'+name);
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size()!=size.width()*size.height()/32) return {};
    const auto data=file.readAll();
    QImage result(size,QImage::Format_ARGB32);
    result.fill(Qt::transparent);
    for (int i=0;i<data.size()/2;++i)
        paintTile(result,i*8%size.width(),i*8/size.width()*8,
                  qFromLittleEndian<quint16>(data.constData()+2*i),palette);
    return result;
}

// Operate on the disposable preview copy only. The original sheet, palette,
// terrain and serialized layer cells remain unchanged.
void Project::applySeason(int season,int weather,const QImage &flower,const QImage &nightFlower)
{
    if (sheet.isNull()) return;
    auto bank=[&](QString name,int index,int p,int count){
        const auto path=seasonalAsset(*this,name);
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return;
        const auto fields=file.readAll().simplified().split(' ');
        if (fields.value(0)!="JASC-PAL" || fields.size()<3+count*3) return;
        for (int i=0;i<count;++i)
            colors[p][index*16+i]=qRgb(fields[3+i*3].toInt(),fields[4+i*3].toInt(),fields[5+i*3].toInt());
    };
    for (int p=0;p<2;++p) {
        const QString period=p?"Night":"Day";
        if (map.name=="forest" && (season==0 || season==2))
            bank("gForest"+seasons[season]+period+"Palette",6,p,16);
        if (map.name=="farm") {
            bank("gFarm"+period+"Palette",8,p,48);
            if (season<3) bank("gFarm"+seasons[season]+"Palette",11,p,64);
        }
        if (map.name=="farm_winter") bank("gFarmWinterPalette",8,p,48);
        if (map.name=="north_side_town" || map.name=="south_side_town" || map.name=="ellen_house") {
            const auto &icon=p && map.name!="ellen_house"?nightFlower:flower;
            if (icon.colorCount()==16)
                for (int i=1;i<16;++i) colors[p][11*16+i]=icon.color(i);
        }
        if (map.outdoor) for (auto &color:colors[p]) color=tint(color,season,weather);
    }
    if (map.name!="farm" && map.name!="farm_winter" && map.name!="north_side_town"
        && map.name!="south_side_town" && map.name!="ellen_house") return;
    const int columns=sheet.width()/8;
    if (map.tileCount<1024) {
        QImage extended(sheet.width(),8*((1024+columns-1)/columns),QImage::Format_Indexed8);
        extended.fill(0);
        for (int y=0;y<sheet.height();++y) memcpy(extended.scanLine(y),sheet.constScanLine(y),sheet.width());
        sheet=extended;
    }
    auto copy=[&](QImage source,int from,int start,int count){
        const int cols=source.width()/8;
        if (source.format()!=QImage::Format_Indexed8 || cols*(source.height()/8)<from+count) return;
        for (int j=0;j<count;++j) for (int y=0;y<8;++y)
            memcpy(sheet.scanLine((start+j)/columns*8+y)+(start+j)%columns*8,
                   source.constScanLine((from+j)/cols*8+y)+(from+j)%cols*8,8);
    };
    if (map.name.startsWith("farm")) {
        auto tiles=[&](QString name){
            const auto path=seasonalAsset(*this,"gFarm"+name);
            return path.isEmpty()?QImage():QImage(path);
        };
        copy(tiles(map.name=="farm"?"NonWinterFieldBaseTiles":"WinterFieldBaseTiles"),0,766,115);
        if (season<3) copy(tiles(seasons[season]+"FieldDetailTiles"),0,881,143);
    } else if (!flower.isNull()) {
        if (map.name=="south_side_town" && season==1) copy(sheet,0x3e8,0x3e4,4);
        copy(flower,0,map.name=="ellen_house"?0x180:0x3e0,4);
    }
}

void Editor::prepareSeason()
{
    seasonView=project;
    const int season=fieldSeason();
    const QString kind=QStringList{"MOON_DROP","PINK_CAT","MAGIC_BLUE"}.value(season);
    const auto flower=fieldIcons.images[0].value(kind);
    seasonView.applySeason(season,date.weather,flower,fieldIcons.images[1].value(kind));
}

QWidget *Editor::fieldPanel()
{
    auto panel=new QWidget;
    auto box=new QVBoxLayout(panel);
    box->setContentsMargins(0,0,0,0);
    fieldList=new QTreeWidget;
    fieldList->setObjectName("fieldList");
    fieldList->setHeaderHidden(true);
    fieldList->setRootIsDecorated(false);
    fieldList->setIconSize({28,24});
    box->addWidget(fieldList,1);
    fieldInfo=label("");
    fieldInfo->setObjectName("fieldInfo");
    fieldInfo->setWordWrap(true);
    fieldInfo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    box->addWidget(fieldInfo);
    itemScript=button("Script","fieldScript");
    box->addWidget(itemScript);
    connect(itemScript,&QPushButton::clicked,this,&Editor::openFieldScript);
    connect(fieldList,&QTreeWidget::itemDoubleClicked,this,[this]{openFieldScript();});
    takeItem=button("Preview removal","takeItem");
    auto reset=button("Restore items","resetItems");
    box->addWidget(takeItem);
    box->addWidget(reset);
    connect(fieldList,&QTreeWidget::currentItemChanged,this,&Editor::updateFieldSelection);
    connect(fieldList,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem *item){
        showItems->setChecked(true);
        const auto p=item->data(0,Area).toRect().center();
        QPoint cell(p.x()/8,p.y()/8);
        centerAt(cell);
        inspect(cell,false);
    });
    connect(takeItem,&QPushButton::clicked,this,[this]{
        auto item=fieldList->currentItem();
        if (!item || item->isHidden()) return;
        item->setData(0,Removed,true);
        updateFieldItems();
    });
    connect(reset,&QPushButton::clicked,this,[this]{
        for (int i=0;i<fieldList->topLevelItemCount();++i)
            fieldList->topLevelItem(i)->setData(0,Removed,false);
        updateFieldItems();
    });
    return panel;
}

void Editor::connectFieldTools()
{
    connect(canvas,&Canvas::fieldContext,this,&Editor::fieldMenu);
    connect(canvas,&Canvas::fieldMoved,this,[this](int row,QPoint delta){
        auto item=fieldList->topLevelItem(row);
        if (!item || item->isHidden()) return;
        changeField(item->data(0,Slot).toString(),item->data(0,Kind).toString(),
            item->data(0,Season).toInt(),item->data(0,Area).toRect().topLeft()+delta);
    });
}

void Editor::loadFieldItems()
{
    originalFields=fields=FieldTable::read(project.root);
    rebuildFields();
}

void Editor::rebuildFields()
{
    fieldList->clear();
    for (const auto &row:fields.rows) {
        if (row.map!=npcMap || row.area.x()>=project.map.width*8 || row.area.y()>=project.map.height*8) continue;
        auto item=new QTreeWidgetItem(fieldList);
        item->setData(0,Slot,row.slot);
        item->setData(0,Kind,row.kind);
        item->setData(0,Season,row.season);
        item->setData(0,Area,row.area);
    }
}

void Editor::fieldMenu(QPoint pixel)
{
    const QPoint cell(pixel.x()/8,pixel.y()/8);
    auto pick=[this,cell]{emit canvas->picked(QRect(cell,QSize(1,1)));};
    if (!showItems->isChecked() || (FieldTable::kinds(npcMap,0).isEmpty() && npcMap!="MAP_FARM")) {
        pick();
        return;
    }
    auto menu=new QMenu(this);
    menu->setObjectName("fieldMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (!fields.valid) menu->addAction(t("Unsupported field item table"))->setEnabled(false);
    else {
        if (fields.fixedSlots()) menu->addAction(t("Fixed save slots"))->setEnabled(false);
        else menu->addAction(t("Add field item"),this,[this,cell]{addField(cell*8);});
        for (const auto &marker:canvas->fieldMarkers()) if (marker.hit(pixel)) {
            const auto item=fieldList->topLevelItem(marker.row);
            const auto slot=item->data(0,Slot).toString();
            const int season=item->data(0,Season).toInt();
            if (fields.fixedSlots()) {
                const auto kind=item->data(0,Kind).toString();
                const auto pos=item->data(0,Area).toRect().topLeft();
                if (season!=4 && kind!="APPLE")
                    menu->addAction(t("Change item")+" · "+item->text(0),this,[this,slot,season,pos,kind]{
                        addField(pos,slot,season,kind);
                    });
                else menu->addAction(slot+" · "+t("Move only"))->setEnabled(false);
            } else menu->addAction(t("Delete item")+" · "+item->text(0),this,[this,slot,season]{
                changeField(slot,{},season,{});
            });
        }
    }
    menu->addSeparator();
    menu->addAction(t("Pick"),this,pick);
    menu->popup(canvas->mapToGlobal(pixel*canvas->scale()));
}

void Editor::addField(QPoint pos,QString existing,int group,QString current)
{
    QDialog dialog(this);
    dialog.setWindowTitle(existing.isEmpty()?t("Add field item"):t("Change item"));
    auto layout=new QFormLayout(&dialog);
    auto season=new QComboBox;
    auto kind=new QComboBox;
    auto notice=new QLabel;
    notice->setWordWrap(true);
    notice->setMinimumWidth(300);
    kind->setIconSize({32,32});
    for (int s=0;s<5;++s)
        if (!FieldTable::kinds(npcMap,s).isEmpty()) season->addItem(gameNames.season(s,t),s);
    season->setCurrentIndex(qMax(0,season->findData(group<0?fieldSeason():group)));
    season->setEnabled(existing.isEmpty());
    layout->addRow(t("Season"),season);
    layout->addRow(t("Items"),kind);
    layout->addRow(notice);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    auto validate=[=]{
        auto trial=fields;
        QString slot=existing;
        auto error=trial.change(slot,npcMap,kind->currentData().toString(),season->currentData().toInt(),
                                pos,QSize(project.map.width,project.map.height)*8);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(error.isEmpty());
        notice->setText(error.isEmpty()?slot+"\n"+(existing.isEmpty()?t("Save slot warning"):t("Fixed save slots")):t(error));
    };
    auto fill=[=]{
        const auto old=current.isEmpty()?kind->currentData():QVariant(current);
        QSignalBlocker guard(kind);
        kind->clear();
        for (const auto &id:FieldTable::kinds(npcMap,season->currentData().toInt())) {
            auto image=fieldIcons.images[0].value(id);
            if (image.isNull()) for (const auto &row:fields.rows) if (row.kind==id) {
                image=seasonView.fieldTilemap(id,row.area.size(),0);
                break;
            }
            kind->addItem(QPixmap::fromImage(image),gameNames.item(id,t),id);
        }
        kind->setCurrentIndex(qMax(0,kind->findData(old)));
        validate();
    };
    connect(season,&QComboBox::currentIndexChanged,&dialog,fill);
    connect(kind,&QComboBox::currentIndexChanged,&dialog,validate);
    fill();
    if (!dialog.exec()) return;
    const int s=season->currentData().toInt();
    if (s<4 && fieldSeason()!=s) {
        findChild<QPushButton*>("season"+seasons[s])->click();
        if (fieldSeason()!=s) return;
    }
    changeField(existing,kind->currentData().toString(),s,pos);
}

void Editor::updateFieldSelection()
{
    auto item=fieldList->currentItem();
    const bool active=item && !item->isHidden() && !item->data(0,Removed).toBool();
    takeItem->setEnabled(active);
    const auto script=active?project.fieldScripts.value(item->data(0,Kind).toString()):QString();
    itemScript->setVisible(!script.isEmpty());
    itemScript->setText(t("Script")+" "+script.section('_',1,1));
    itemScript->setToolTip(script);
    itemScript->setEnabled(!script.isEmpty() && project.scripts().contains(script));
    fieldInfo->setText(active?item->data(0,Details).toString():t("Select an item on the map or list."));
    fieldInfo->setToolTip(active?item->toolTip(0):QString());
}

void Editor::openFieldScript()
{
    auto item=fieldList->currentItem();
    if (!item || item->isHidden()) return;
    const auto script=project.fieldScripts.value(item->data(0,Kind).toString());
    if (!script.isEmpty()) displayScript(script);
    else status->setText(item->data(0,Details).toString().replace('\n'," · "));
}

void Editor::syncFieldEvents()
{
    // Runtime interactions are separate from the editable terrain dictionary.
    const auto current=eventKey();
    for (int i=events->topLevelItemCount()-1;i>=0;--i)
        if (events->topLevelItem(i)->data(1,Qt::UserRole+2).toBool())
            delete events->takeTopLevelItem(i);
    for (const auto &marker:canvas->fieldMarkers()) {
        if (marker.script.isEmpty()) continue;
        const auto p=marker.tiles().topLeft()/8;
        auto item=new QTreeWidgetItem(events,{t("Items")+" "+marker.script.section('_',1,1),
            fieldList->topLevelItem(marker.row)->text(0)});
        item->setData(0,Qt::UserRole,p.y()*project.map.width+p.x());
        item->setData(1,Qt::UserRole,marker.script);
        item->setData(1,Qt::UserRole+1,"field/"+marker.script+"/"+QString::number(marker.row));
        item->setData(1,Qt::UserRole+2,true);
        item->setToolTip(1,marker.title);
        item->setForeground(0,QColor("#80491e"));
        if (item->data(1,Qt::UserRole+1).toString()==current) events->setCurrentItem(item);
    }
}

void Editor::updateFieldItems()
{
    if (project.map.name.isEmpty()) return;
    QList<Canvas::FieldMarker> markers;
    const int paletteIndex=qBound(0,palette->currentIndex(),1);
    QHash<QString,QImage> cache;
    const bool searching=findChild<QTabWidget*>("catalog")->currentIndex()==3;
    for (int i=0;i<fieldList->topLevelItemCount();++i) {
        auto item=fieldList->topLevelItem(i);
        const int season=item->data(0,Season).toInt();
        const auto kind=item->data(0,Kind).toString();
        const auto name=gameNames.item(kind,t);
        const auto area=item->data(0,Area).toRect();
        auto title=gameNames.season(season,t)+" · "+name;
        auto details=title+QString("  (%1, %2)  %3×%4\n").arg(area.x()).arg(area.y()).arg(area.width()).arg(area.height());
        // FieldItemState::PickUp and ApplyToolHitToFieldItem. Tool power must
        // exceed the threshold before any remaining power damages the object.
        const bool stone=kind=="LARGE_STONE" || kind=="HUGE_STONE";
        const bool wood=kind=="BRANCHES" || kind=="STUMP";
        if (stone) details+=t("Hammer")+" · "+t("Power > %1").arg(kind=="HUGE_STONE"?7:2);
        else if (wood) {
            if (kind=="BRANCHES") details+=t("Pick up")+" / ";
            details+=t("Axe")+" · "+t("Power > %1").arg(kind=="STUMP"?1:0)
                +" · "+t("Lumber +%1").arg(kind=="STUMP"?6:1);
        } else details+=t("Pick up");
        const auto script=project.fieldScripts.value(kind);
        if (!script.isEmpty()) details+="\n"+t("Use")+" · "+script.section('_',1,1);
        const auto slot=item->data(0,Slot).toString();
        if (kind=="APPLE") details+="\n"+t("Reserved for fall apples");
        if (season==4) details+="\n"+(kind=="BRANCHES"?t("No durability"):t("Durability %1").arg(kind=="HUGE_STONE"?1:6));
        details+="\n"+slot+"\n"+fields.site(slot);
        const auto tip=details+(script.isEmpty()?QString():"\n"+script)+" · FIELD_ITEM_"+kind;
        item->setText(0,title+QString("  %1,%2").arg(area.x()).arg(area.y()));
        item->setToolTip(0,tip);
        item->setData(0,Details,details);
        item->setHidden((season!=4 && season!=fieldSeason())
            || (searching && !tip.contains(search->text().trimmed(),Qt::CaseInsensitive))
            || item->data(0,Removed).toBool());
        if (item->isHidden()) continue;
        if (!cache.contains(kind)) {
            auto image=fieldIcons.images[paletteIndex].value(kind);
            if (image.isNull()) image=seasonView.fieldTilemap(kind,area.size(),paletteIndex);
            else if (project.map.outdoor) {
                for (int j=1;j<image.colorCount();++j)
                    image.setColor(j,tint(image.color(j),fieldSeason(),date.weather));
            }
            cache.insert(kind,image);
        }
        const auto sprite=cache.value(kind);
        item->setIcon(0,QPixmap::fromImage(sprite));
        if (!showItems->isChecked()) continue;
        const QColor color(stone?"#354264":wood?"#863f1f":"#00664d");
        auto action=stone?t("Hammer"):wood?t("Axe"):t("Pick up");
        if (kind=="BRANCHES") action=t("Pick up")+"/"+action;
        if (!script.isEmpty()) action+=" · A "+script.section('_',1,1);
        markers.append({area,tip,action,script,color,i,sprite});
    }
    canvas->setFieldMarkers(markers);
    updateFieldSelection();
    syncFieldEvents();
    render();
    if (canvas->inBounds(canvas->selected())) inspect(canvas->selected(),false);
}
