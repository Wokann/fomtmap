#include "preferences.h"
#include "editor.h"
#include "scriptformat.h"
#include "scheduleroute.h"
#include "routeplayer.h"
#include <QtWidgets>
#include <algorithm>

QImage Editor::componentSheet(int size)
{
    const auto &map=displayed();
    const auto &cells=map.cells[active()];
    if (cells.isEmpty()) return {};
    const auto image=(previewing?preview:project).render(palette->currentIndex(),1<<active());
    QSet<QVector<int>> seen;
    struct Part { QPoint origin; QVector<int> cells; int contrast; };
    QVector<Part> parts;
    const int columns=16/size;
    for (int top=0;top<map.height;top+=size)
        for (int left=0;left<map.width;left+=size) {
            QVector<int> block;
            bool visible=false;
            for (int row=0;row<size;++row)
                for (int col=0;col<size;++col) {
                    const int entry=left+col<map.width && top+row<map.height?
                        cells.at((row+top)*map.width+left+col):-1;
                    if (entry>=0 && (entry&1023)!=1023 && entry>>12) visible=true;
                    block<<entry;
                }
            if (!visible || seen.contains(block)) continue;
            seen.insert(block);
            int darkest=255,lightest=0;
            for (int row=top*8;row<qMin((top+size)*8,image.height());++row) {
                const auto pixels=reinterpret_cast<const QRgb*>(image.constScanLine(row));
                for (int col=left*8;col<qMin((left+size)*8,image.width());++col) {
                    const int intensity=qGray(pixels[col]);
                    darkest=qMin(darkest,intensity);
                    lightest=qMax(lightest,intensity);
                }
            }
            parts.append({{left,top},block,lightest-darkest});
        }
    if (parts.isEmpty()) return {};
    std::stable_sort(parts.begin(),parts.end(),[](const Part &left,const Part &right){
        return left.contrast/48>right.contrast/48;
    });
    const int height=((parts.size()+columns-1)/columns)*size;
    componentCells.fill(-1,16*height);
    QImage result(128,height*8,QImage::Format_ARGB32);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    for (int index=0;index<parts.size();++index) {
        const auto &part=parts.at(index);
        const QPoint dest=QPoint(index%columns,index/columns)*size;
        painter.drawImage(dest*8,image,QRect(part.origin*8,QSize(size*8,size*8)));
        for (int row=0;row<size;++row)
            for (int col=0;col<size;++col)
                componentCells[(dest.y()+row)*16+dest.x()+col]=part.cells.at(row*size+col);
    }
    return result;
}

void Editor::pickArea(QRect area,bool fromMap)
{
    if (previewing || project.map.name.isEmpty()) return;
    const bool raw=!fromMap && tileMode->currentIndex()==1;
    if (!fromMap && !componentCells.isEmpty() && area.size()==QSize(1,1)) {
        const int size=tileMode->currentIndex()==0?4:2;
        const QRect group(area.left()/size*size,area.top()/size*size,size,size);
        if (componentCells.at(group.bottom()*16+group.right())>=0) area=group;
    }
    if (raw && active()<0) layer->button(0)->setChecked(true);
    const int channel=active();
    const auto &map=project.map;
    if (channel<0?map.grid.isEmpty():map.cells[channel].isEmpty()) return;
    QVector<int> data;
    for (int row=area.top();row<=area.bottom();++row)
        for (int col=area.left();col<=area.right();++col) {
            if (!fromMap && !componentCells.isEmpty()) {
                const int tile=componentCells.at(row*16+col);
                if (tile<0) return;
                data<<tile;
                continue;
            }
            if (!raw) {
                data<<value(channel,row*map.width+col);
                continue;
            }
            int tile=row*16+col;
            if (tile>=map.tileCount || tile==1023) return;
            data<<(tile|(bank->currentData().toInt()<<12)|(flipX->isChecked()<<10)|(flipY->isChecked()<<11));
        }
    const int first=data.first();
    if (channel<0) {terrainAction->setCurrentIndex(0);terrain->setCurrentIndex(first);}
    else {
        brush=first&1023;
        if (!raw && tileMode->currentIndex()==1 && first>>12) {
            bank->setCurrentIndex((first>>12)-1);
            flipX->setChecked(first&1024);
            flipY->setChecked(first&2048);
        }
    }
    stamp=data;
    stampLayer=channel;
    stampSize=area.size();
    atlas->select(fromMap && tileMode->currentIndex()!=3?QPoint(-1,-1):area.topLeft());
    updateBrush();
    if (fromMap) inspect(area.topLeft());
    if (data.size()>1 || tools->checkedId()!=Canvas::Fill) tools->button(Canvas::Paint)->click();
}

void Editor::configureEvent()
{
    const auto cell=canvas->selected();
    auto &map=project.map;
    if (!canvas->inBounds(cell) || previewing || map.grid.isEmpty()) {
        status->setText(t("Select a cell first"));
        return;
    }
    const int index=cell.y()*map.width+cell.x();
    auto entry=map.attributes.at(map.grid.at(index));
    QDialog dialog(this);
    dialog.setWindowTitle(t("Set event")+QString(" (%1, %2)").arg(cell.x()).arg(cell.y()));
    auto form=new QFormLayout(&dialog);
    auto blocked=new QCheckBox(t("Blocked"));
    auto water=new QCheckBox(t("Water"));
    blocked->setChecked(entry.blocked);
    water->setChecked(entry.water);
    form->addRow(blocked,water);
    auto picker=[&](QString key,QString current){
        auto combo=new QComboBox;
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        combo->setMinimumWidth(460);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->addItem("");
        combo->addItems(project.scripts());
        combo->setCurrentText(current);
        combo->completer()->setFilterMode(Qt::MatchContains);
        combo->completer()->setCaseSensitivity(Qt::CaseInsensitive);
        auto line=new QHBoxLayout;
        line->addWidget(combo,1);
        auto add=new QPushButton(t("New event"));
        add->setObjectName("new"+key);
        line->addWidget(add);
        connect(add,&QPushButton::clicked,&dialog,[this,combo,&dialog]{
            const auto symbol=createEvent();
            if (symbol.isEmpty()) return;
            for (auto picker:dialog.findChildren<QComboBox*>()) picker->addItem(symbol);
            combo->setCurrentText(symbol);
        });
        form->addRow(t(key),line);
        return combo;
    };
    auto step=picker("Step",entry.step);
    auto use=picker("Use",entry.interact);
    form->addRow(new QLabel(t("Empty clears the trigger")));
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if (!dialog.exec()) return;
    entry.blocked=blocked->isChecked();
    entry.water=water->isChecked();
    entry.step=step->currentText().trimmed();
    entry.interact=use->currentText().trimmed();
    for (const auto &symbol:{entry.step,entry.interact})
        if (!symbol.isEmpty() && !project.scripts().contains(symbol)) {
            status->setText(t("No matching script"));
            return;
        }
    originalCount=map.attributes.size();
    const int next=project.eventIndex(entry);
    if (next<0) { status->setText(t("Cannot extend terrain table")); return; }
    if (map.grid[index]==next) return;
    strokeLayer=-1;
    before={{index,map.grid[index]}};
    map.grid[index]=next;
    finish();
    terrain->setCurrentIndex(next);
    overlay->button(2)->setChecked(true);
    inspect(cell,true);
}

void Editor::followSymbol(const QString &symbol)
{
    if (project.scripts().contains(symbol)) {
        if (symbol!=viewedScripts.value(viewedScripts.size()-1)) displayScript(symbol);
        return;
    }
    if (symbol.startsWith("MAP_")) {
        const auto name=project.layoutForMap(symbol,date.season==3);
        if (project.names.contains(name)) navigate(name,true,true);
        else status->setText(t("Layout removed")+" "+symbol);
        return;
    }
    if (symbol.isEmpty()) return;
    auto cursor=regional->document()->find(QRegularExpression("\\b"+QRegularExpression::escape(symbol)+R"(\b(?=\s*\[))"));
    if (cursor.isNull()) {
        if (symbol.startsWith("gText")) status->setText(t("Missing text: %1").arg(symbol));
        return;
    }
    regional->setTextCursor(cursor);
    regional->setFocus();
    regional->centerCursor();
    QTextEdit::ExtraSelection focus;
    focus.cursor=cursor;
    focus.format.setBackground(QColor("#ffdf7a"));
    regional->setExtraSelections({focus});
}

void Editor::updateEventLinks(const QString &symbol)
{
    auto links=findChild<QComboBox*>("eventLinks");
    links->clear();
    links->setProperty("symbol",symbol);
    for (const auto &name:project.eventMaps.value(symbol)) links->addItem(name,name);
    const auto sites=project.eventSites.value(symbol);
    for (const auto &site:sites) links->addItem(site,site);
    links->setToolTip((project.eventMaps.value(symbol)+sites).join("\n"));
}

void Editor::openEvent(QString symbol)
{
    const auto target=project.eventMaps.value(symbol).value(0);
    if (!target.isEmpty() && !navigate(target)) return;
    displayScript(symbol);
    if (viewedScripts.isEmpty() || viewedScripts.last()!=symbol) return;
    view->show();
    updateEventLinks(symbol);
    const auto sites=project.eventSites.value(symbol);
    for (int index=0;index<events->topLevelItemCount();++index) {
        auto item=events->topLevelItem(index);
        if (item->data(1,Qt::UserRole).toString()!=symbol) continue;
        events->setCurrentItem(item);
        emit events->itemClicked(item,1);
        break;
    }
    if (target.isEmpty() || !sites.isEmpty())
        status->setText((target.isEmpty()?t("No static map"):target)+"  "+sites.join(", "));
}

QString Editor::localKey() const
{
    const auto hash=QCryptographicHash::hash(project.root.toUtf8(),QCryptographicHash::Sha256).toHex();
    return "scenes/"+hash+"/"+project.map.name;
}

void Editor::loadScenes()
{
    const auto &map=project.map;
    for (const auto &record:editorSettings().value(localKey()).toList()) {
        const auto fields=record.toMap();
        ScenePatch patch;
        patch.area=fields.value("area").toRect();
        const auto channel=fields.value("channel",-1).toInt();
        const auto tiles=fields.value("tiles").toList();
        if (channel<0 || channel>=3 || map.cells[channel].isEmpty() ||
            fields.value("sheet").toString()!=map.tiles || !patch.area.isValid() ||
            !QRect(0,0,map.width,map.height).contains(patch.area) ||
            tiles.size()!=patch.area.width()*patch.area.height()) continue;
        for (const auto &tile:tiles) patch.layers[channel].append(tile.toUInt());
        patch.symbol="local:"+fields.value("name").toString();
        patch.label=fields.value("name").toString();
        patch.group="Local scene";
        patch.condition=t("Local only");
        patch.source=map.layers[channel];
        scenes.patches.append(patch);
    }
}

void Editor::addScene()
{
    auto cell=canvas->selected();
    if (previewing || stamp.isEmpty() || stampLayer<0 ||
        !QRect(0,0,project.map.width,project.map.height).contains(QRect(cell,stampSize))) {
        QMessageBox::information(this,t("Local scene"),t("Pick a component and inspect a destination on the base layout"));
        return;
    }
    auto name=QInputDialog::getText(this,t("Local scene"),t("Local only")).trimmed();
    if (name.isEmpty()) return;
    auto settings=editorSettings();
    auto records=settings.value(localKey()).toList();
    for (const auto &record:records)
        if (record.toMap().value("name")==name) { status->setText(t("Duplicate name")); return; }
    QVariantList tiles;
    for (int tile:stamp) tiles.append(tile);
    records.append(QVariantMap{{"name",name},{"sheet",project.map.tiles},{"tiles",tiles},
                               {"area",QRect(cell,stampSize)},{"channel",stampLayer}});
    settings.setValue(localKey(),records);
    scenes=Scenes::read(project);
    loadScenes();
    listScenes();
    sceneList->topLevelItem(scenes.patches.size()-1)->setCheckState(0,Qt::Checked);
}

void Editor::removeScene()
{
    const int index=sceneList->indexOfTopLevelItem(sceneList->currentItem());
    if (index<0 || !scenes.patches.at(index).symbol.startsWith("local:")) return;
    const auto name=scenes.patches.at(index).label;
    if (QMessageBox::question(this,t("Remove local scene"),name)!=QMessageBox::Yes) return;
    auto settings=editorSettings();
    auto records=settings.value(localKey()).toList();
    records.erase(std::remove_if(records.begin(),records.end(),[&](const QVariant &record){
        return record.toMap().value("name")==name;
    }),records.end());
    settings.setValue(localKey(),records);
    QSignalBlocker guard(sceneList);
    delete sceneList->takeTopLevelItem(index);
    scenes.patches.removeAt(index);
    rememberScenes();
    listScenes();
    previewScenes();
}

void Editor::updateNpcReferences()
{
    npcReferences->clear();
    npcReferences->addItem(t("Map references")+" · "+npcMap);
    if (!npcMap.isEmpty()) {
        const QRegularExpression token("\\b"+QRegularExpression::escape(npcMap)+"\\b");
        for (auto block=mary->document()->begin();block.isValid();block=block.next()) {
            const auto line=block.text().trimmed();
            if (!token.match(line).hasMatch()) continue;
            npcReferences->addItem(QString::number(block.blockNumber()+1)+" · "+line,block.blockNumber()+1);
            npcReferences->setItemData(npcReferences->count()-1,line,Qt::ToolTipRole);
        }
    }
    npcReferences->setEnabled(npcReferences->count()>1);
}

void Editor::locateNpcReference(int index)
{
    if (index<1 || index>=npcReferences->count()) return;
    npcReferences->setCurrentIndex(index);
    mary->goToLine(npcReferences->itemData(index).toInt());
    auto cursor=mary->document()->find(npcMap,mary->textCursor(),QTextDocument::FindWholeWords);
    if (!cursor.isNull()) mary->setTextCursor(cursor);
    mary->setFocus();
    mary->centerCursor();
}

void Editor::showNpc(int row)
{
    auto item=routes->topLevelItem(row);
    if (!item || item->isHidden()) return;
    const auto script=item->data(0,Qt::UserRole+3).toString();
    if (project.scripts().contains(script)) {
        if (viewedScripts.isEmpty() || viewedScripts.last()!=script) displayScript(script);
        if (viewedScripts.isEmpty() || viewedScripts.last()!=script) return;
        revealScript();
        scripts->setCurrentText(script);
        activateSource(mary);
        locateNpcReference(1);
    }
    routes->setCurrentItem(item);
    routes->scrollToItem(item);
    if (groupFrame>=0 && mainPlayer->hasPosition()) {
        allNpcs->show();
        mainPlayer->seekTo(groupFrame);
    } else updateNpcs();
    const auto path=item->data(0,Qt::UserRole).value<QPolygon>();
    auto point=path.value(0);
    for (const auto &person:canvas->visibleActors())
        if (person.row==row) point=person.position;
    if (!path.isEmpty()) centerAt(point/8);
    status->setText(item->toolTip(0));
}

static void orderActors(QList<Canvas::Actor> &visible)
{
    std::stable_sort(visible.begin(),visible.end(),[](const auto &a,const auto &b){
        if (a.focused!=b.focused) return b.focused;
        return a.position.y()<b.position.y();
    });
}

void Editor::focusGroup()
{
    // Center the most populated part of the current map without changing zoom.
    const auto &people=canvas->visibleActors();
    const auto extent=view->viewport()->size()/canvas->scale();
    const QRect bounds(0,0,project.map.width*8,project.map.height*8);
    int best=0;
    QPoint target;
    for (const auto &person:people) {
        const auto p=person.position-QPoint(0,16);
        if (!bounds.contains(p)) continue;
        QRect area(QPoint(),extent);
        area.moveCenter(p);
        QPolygon group;
        for (const auto &other:people) {
            auto q=other.position-QPoint(0,16);
            if (area.contains(q) && bounds.contains(q)) group<<q;
        }
        if (group.size()>best) {
            best=group.size();
            target=group.boundingRect().center();
        }
    }
    if (best) centerAt(target/8);
}

void Editor::markGroup(const QSet<int> &rows)
{
    if (activeRows==rows) return;
    for (int index:activeRows-rows)
        if (auto item=routes->topLevelItem(index)) item->setBackground(0,QBrush());
    for (int index:rows-activeRows)
        if (auto item=routes->topLevelItem(index)) item->setBackground(0,QColor("#cef3ea"));
    activeRows=rows;
}

void Editor::returnToGroup()
{
    routes->setCurrentItem(nullptr);
    if (!search->text().isEmpty()) search->clear();
    else if (groupFrame>=0 && mainPlayer->hasPosition()) {
        allNpcs->hide();
        mainPlayer->seekTo(groupFrame);
    } else updateNpcs();
}

void Editor::prepareGroupPlayer()
{
    struct Track {
        int row,begin,end,facing;
        QString name,title;
        ScheduleRoute motion;
        qint64 duration;
    };
    QList<Track> tracks;
    const QRect bounds(0,0,project.map.width*8,project.map.height*8);
    for (int row=0;row<routes->topLevelItemCount();++row) {
        auto item=routes->topLevelItem(row);
        if (item->data(0,Qt::UserRole+9).toBool()) continue;
        const auto path=item->data(0,Qt::UserRole).value<QPolygon>();
        if (std::none_of(path.cbegin(),path.cend(),[&](QPoint p){return bounds.contains(p);})) continue;
        auto motion=item->data(0,Qt::UserRole+8).value<ScheduleRoute>();
        tracks.append({row,item->data(0,Qt::UserRole+1).toInt()*25,item->data(0,Qt::UserRole+2).toInt()*25,
            item->data(0,Qt::UserRole+5).toInt(),item->data(0,Qt::UserRole+4).toString(),item->text(0),
            motion,motion.duration()});
    }
    if (tracks.isEmpty()) return;
    const int start=(QTime(6,0).secsTo(groupStart->time())/60+1440)%1440;
    mainPlayer->setDuration(groupSpan->currentData().toInt()*25);
    mainPlayer->setGameStart(start);
    mainPlayer->show();
    groupRange->show();
    mainPlayer->reset=[this]{
        groupFrame=-1;
        markGroup({});
        renderOverview();
    };
    mainPlayer->draw=[this,tracks,start,first=true](qint64 current) mutable {
        groupFrame=current;
        const int now=(start*25+current)%(1440*25);
        // No save data: resolve overlapping alternatives once per character,
        // preferring moving schedules, then the most recent departure.
        QMap<QString,const Track*> chosen;
        for (const auto &track:tracks) {
            if (now<track.begin || now>=track.end) continue;
            const auto previous=chosen.value(track.name);
            if (previous) {
                if (previous->duration && !track.duration) continue;
                if (bool(previous->duration)==bool(track.duration) && previous->begin>=track.begin) continue;
            }
            chosen[track.name]=&track;
        }
        QList<Canvas::Actor> visible;
        QList<QPolygon> paths;
        QSet<int> rows;
        const auto selected=routes->currentItem();
        const auto focus=selected?selected->data(0,Qt::UserRole+4).toString():QString();
        canvas->setRoute({});
        for (const auto track:chosen) {
            rows.insert(track->row);
            const auto path=track->motion.path();
            auto point=path.first();
            int facing=track->facing;
            auto idle=actors.frames.value(track->name);
            auto sprite=idle.value(facing);
            QString badge;
            if (track->duration) {
                qint64 local=now-track->begin;
                if (track->motion.speed) local%=track->duration;
                if (local>=track->duration) {
                    point=path.last();
                    sprite=idle.value(track->motion.frameAt(track->duration-1).facing);
                } else {
                    const auto sample=track->motion.frameAt(local);
                    point=sample.position.toPoint();
                    facing=sample.facing;
                    auto frames=actors.walking.value(track->name).value(facing);
                    sprite=sample.waiting || frames.isEmpty()?idle.value(facing):frames.at((local/7)%frames.size());
                    if (sample.waiting) badge=t("Wait %1 f").arg(sample.left);
                }
                if (showRoutes->isChecked()) {
                    if (track->name==focus) canvas->setRoute(path,track->title);
                    else if (!paths.contains(path)) paths<<path;
                }
            }
            if (!sprite.isNull()) visible.append({track->row,point,sprite,track->title,badge,track->name==focus});
        }
        orderActors(visible);
        canvas->setPaths(paths);
        canvas->setActors(visible);
        markGroup(rows);
        if (first && !visible.isEmpty()) {
            focusGroup();
            first=false;
        }
    };
    if (groupFrame>=0) mainPlayer->seekTo(groupFrame);
}

void Editor::prepareMainPlayer()
{
    markGroup({});
    mainPlayer->setDuration(0);
    mainPlayer->hide();
    mainPlayer->setGameStart(-1);
    groupRange->hide();
    auto item=routes->currentItem();
    allNpcs->setVisible(item && !item->isHidden());
    if (!showNpcs->isChecked()) return;
    if (filterNpcDate() || groupFrame>=0 || !item || item->isHidden()) { prepareGroupPlayer(); return; }
    const auto name=item->data(0,Qt::UserRole+4).toString();
    const auto path=item->data(0,Qt::UserRole).value<QPolygon>();
    if (path.size()<2) { prepareGroupPlayer(); return; }
    const auto file=project.root+"/src/npc_schedule_"+name+".cc";
    auto route=item->data(0,Qt::UserRole+8).value<ScheduleRoute>();
    if (route.json()?!route.current():QFileInfo(file).canonicalFilePath()!=file ||
        !route.load(file,item->data(0,Qt::UserRole+6).toInt(),item->data(0,Qt::UserRole+7).toByteArray(),path)) {
        status->setText(t("Route changed or unsupported"));
        return;
    }
    mainPlayer->setDuration(route.duration());
    mainPlayer->show();
    const auto initial=canvas->visibleActors();
    mainPlayer->reset=[this]{renderOverview();};
    const int row=routes->indexOfTopLevelItem(item);
    const QString title=item->text(0);
    mainPlayer->draw=[=](qint64 current){
        const auto sample=route.frameAt(current);
        if (!sample.node) return;
        auto frames=actors.walking.value(name).value(sample.facing);
        auto sprite=sample.waiting || frames.isEmpty()?actors.frames.value(name).value(sample.facing):
            frames.at((current/7)%frames.size());
        const auto point=sample.position.toPoint();
        auto badge=sample.waiting?t("Wait %1 f").arg(sample.left):QString();
        auto visible=initial;
        visible.erase(std::remove_if(visible.begin(),visible.end(),[row](const auto &actor){
            return actor.row==row;
        }),visible.end());
        visible.append({row,point,sprite,title,badge,true});
        canvas->setActors(visible);
        view->ensureVisible(point.x()*canvas->scale(),(point.y()-16)*canvas->scale(),50,80);
    };
}

void Editor::updateNpcs()
{
    renderOverview();
    prepareMainPlayer();
}

void Editor::renderOverview()
{
    QList<Canvas::Actor> visible;
    canvas->setRoute({});
    QList<QPolygon> paths;
    if (showNpcs->isChecked() || showRoutes->isChecked()) {
        auto selected=routes->currentItem();
        if (selected && selected->isHidden()) selected=nullptr;
        QSet<QPair<QString,QPair<int,int>>> seen;
        for (int row=0;row<routes->topLevelItemCount();++row) {
            auto item=routes->topLevelItem(row);
            if (item->isHidden()) continue;
            if (selected && selected!=item && selected->data(0,Qt::UserRole+4)==item->data(0,Qt::UserRole+4)) continue;
            const auto path=item->data(0,Qt::UserRole).value<QPolygon>();
            if (path.isEmpty()) continue;
            if (showRoutes->isChecked()) {
                if (selected==item) canvas->setRoute(path,item->text(0));
                else if (path.size()>1 && !paths.contains(path)) paths.append(path);
            }
            if (!showNpcs->isChecked()) continue;
            const auto name=item->data(0,Qt::UserRole+4).toString();
            const auto facing=item->data(0,Qt::UserRole+5).toInt();
            const auto frame=actors.frames.value(name).value(facing);
            if (frame.isNull()) continue;
            const QRect bounds(0,0,project.map.width*8,project.map.height*8);
            auto position=path.first();
            for (const auto &point:path) {
                if (bounds.contains(QRect(point-QPoint(12,32),QSize(24,36)))) {
                    position=point;
                    break;
                }
            }
            if (!bounds.contains(position) || seen.contains({name,{position.x(),position.y()}})) continue;
            seen.insert({name,{position.x(),position.y()}});
            visible.append({row,position,frame,item->text(0)+"\n"+item->toolTip(0),{},selected==item});
        }
        orderActors(visible);
    }
    canvas->setPaths(paths);
    canvas->setActors(visible);
}

void Editor::loadRoutes()
{
    groupFrame=-1;
    scheduleTables.clear();
    activeRows.clear();
    routes->clear();
    npcMap=project.locationForLayout(project.map.name);
    if (npcMap.isEmpty()) return;
    const auto layout=npcMap.mid(4).toLower();
    const auto level=project.mapSources.regular.contains(npcMap)?
        project.mapSources.levels.value(npcMap).key(project.map.name,0):
        (project.map.name==layout?0:project.map.name.right(1).toInt());
    QFile constants(ScriptFormat::constants(project.root,"maps"));
    if (!constants.open(QIODevice::ReadOnly)) return;
    const auto match=QRegularExpression("\\bMAP_"+QRegularExpression::escape(layout.toUpper())+
        R"(\s*=\s*(0x[\da-fA-F]+|\d+))").match(QString::fromUtf8(constants.readAll()));
    if (!match.hasMatch()) return;
    const int location=match.captured(1).toInt(nullptr,0);
    auto show=[&](QString name,QString file,int index,int facing,const ScheduleRoute &motion,
                  const QMap<QPair<int,int>,QStringList> &times,QByteArray digest){
        // The logical location is shared by all upgrade levels. Construction
        // happens in the previous room. Family routines use the large house.
        if (layout=="farmhouse") {
            if (name=="gotz" && index>=18 && index<=20 && index-18!=level) return;
            if (level<2 && QStringList{"ann","elli","karen","mary","popuri","child"}.contains(name)) return;
        }
        if (name=="gotz" && (layout=="barn" || layout=="chicken_coop") && level>0) return;
        const auto line=motion.path();
        auto clock=[](int minute){return QTime(6,0).addSecs(minute*60).toString("HH:mm");};
        for (auto time=times.cbegin();time!=times.cend();++time) {
            auto title=clock(time.key().first)+"–"+clock(time.key().second)+"  "+
                gameNames.actor(name)+"  #"+QString::number(index);

            const auto symbol=actors.scripts.value(name);
            const auto frame=actors.frames.value(name).value(facing);
            const QRect bounds(0,0,project.map.width*8,project.map.height*8);
            if (std::none_of(line.cbegin(),line.cend(),[&](QPoint p){return bounds.contains(p);}))
                title+=" · "+t("Off map");
            auto item=new QTreeWidgetItem(routes,{title});
            if (!frame.isNull()) item->setIcon(0,QPixmap::fromImage(frame.copy(32,32,32,40)));
            item->setData(0,Qt::UserRole+3,symbol);
            item->setData(0,Qt::UserRole+4,name);
            item->setData(0,Qt::UserRole+11,QString("%1:%2:%3:%4").arg(name).arg(index)
                          .arg(time.key().first).arg(time.key().second));
            item->setData(0,Qt::UserRole+5,facing);
            item->setData(0,Qt::UserRole+6,index);
            item->setData(0,Qt::UserRole+7,digest);
            item->setData(0,Qt::UserRole+10,time.value());
            item->setData(0,Qt::UserRole+8,QVariant::fromValue(motion));
            item->setToolTip(0,t("Possible route")+" · "+file+" · entries: "+time.value().join(", ")+"\n"+
                (project.scripts().contains(symbol)?symbol:t("NPC script missing")));
            item->setData(0,Qt::UserRole,QVariant::fromValue(line));
            item->setData(0,Qt::UserRole+1,time.key().first);
            item->setData(0,Qt::UserRole+2,time.key().second);
        }
    };
    for (auto it=project.schedules.cbegin();it!=project.schedules.cend();++it) {
        const auto &npc=it.value();
        scheduleTables.insert(it.key(),npc.choices);
        for (int id=0;id<npc.paths.size();++id) {
            const auto &path=npc.paths.at(id);
            if (path.map!=npcMap || path.map=="MAP_NONE") continue;
            QMap<QPair<int,int>,QStringList> times;
            for (int n=0;n<npc.tables.size();++n) {
                const auto &table=npc.tables.at(n);
                for (int j=0;j<table.size();++j) if (table[j].path==id)
                    times[{table[j].minute,j+1<table.size()?table[j+1].minute:1440}]<<QString::number(n);
            }
            show(it.key(),"data/npcs/"+it.key()+(npc.merged?"/schedule.json":"/paths.json"),id,path.facing,path.route,times,{});
        }
    }
    const QDir folder(project.root+"/src");
    const QRegularExpression payload(R"(\{\s*(?:\w+\.points_(\d+),\s*ARRAY_COUNT\([^)]+\)|nullptr,\s*0),\s*(-?\d+),\s*(-?\d+),\s*(\d+),\s*(\d+),\s*(true|false|[01])\s*\})");
    const QRegularExpression section(R"(//\s*(entries|points)_(\d+)\s*\{([\s\S]*?)\n\s*\},)");
    const QRegularExpression entry(R"(\{\s*(0x[\da-fA-F]+|\d+),\s*&\w+\.payload_storage\[(\d+)\])");
    for (const auto &file:folder.entryList({"npc_schedule_*.cc"},QDir::Files)) {
        QFile input(folder.filePath(file));
        if (!input.open(QIODevice::ReadOnly)) continue;
        const auto bytes=input.readAll();
        const auto digest=QCryptographicHash::hash(bytes,QCryptographicHash::Sha256);
        const auto body=QString::fromUtf8(bytes);
        const auto name=file.mid(13).chopped(3);
        if (project.schedules.contains(name)) continue;
        scheduleTables.insert(name,ScheduleDate::tables(body));
        QHash<int,QString> points,entries;
        for (auto iter=section.globalMatch(body);iter.hasNext();) {
            const auto part=iter.next();
            (part.captured(1)=="points"?points:entries).insert(part.captured(2).toInt(),part.captured(3));
        }
        // Ellen has two inline one-entry tables pointing at a shared payload.
        if (name=="ellen" && entries.isEmpty()) {
            static const QRegularExpression single(R"(\{\s*(\d+),\s*&(\w+)\.payload\s*\})");
            for (auto i=single.globalMatch(body);i.hasNext();) {
                const auto m=i.next();
                entries.insert(entries.size(),"{ "+m.captured(1)+", &"+m.captured(2)+".payload_storage[0] }");
            }
        }
        int index=-1;
        for (auto iter=payload.globalMatch(body);iter.hasNext();) {
            const auto path=iter.next();
            ++index;
            if (path.captured(4).toInt()!=location) continue;

            QPoint pos(path.captured(2).toInt(),path.captured(3).toInt());
            const bool speed=path.captured(6)=="true" || path.captured(6)=="1";
            auto motion=ScheduleRoute::forPreview(pos,speed,path.captured(1).isEmpty()?QString():points.value(path.captured(1).toInt()));
            QMap<QPair<int,int>,QStringList> times;
            for (auto table=entries.cbegin();table!=entries.cend();++table) {
                auto items=entry.globalMatch(table.value());
                while (items.hasNext()) {
                    auto item=items.next();
                    if (item.captured(2).toInt()!=index) continue;
                    int start=item.captured(1).toInt(nullptr,0);
                    int end=items.hasNext()?items.peekNext().captured(1).toInt(nullptr,0):1440;
                    times[{start,end}]<<QString::number(table.key());
                }
            }
            show(name,file,index,path.captured(5).toInt(),motion,times,digest);
        }
    }
    routes->sortItems(0,Qt::AscendingOrder);
    // Prefer a time with multiple characters on distinct paths.
    if (!filterNpcDate() && routes->property("minute").toInt()<0) {
        QSignalBlocker guard(groupStart);
        int start=0,best=0;
        QMap<int,QList<QTreeWidgetItem*>> moving;
        for (int i=0;i<routes->topLevelItemCount();++i) {
            auto item=routes->topLevelItem(i);
            if (item->data(0,Qt::UserRole).value<QPolygon>().size()>1)
                moving[item->data(0,Qt::UserRole+1).toInt()].append(item);
        }
        QMap<QString,QTreeWidgetItem*> active;
        for (auto it=moving.cbegin();it!=moving.cend();++it) {
            const int minute=it.key();
            for (auto entry=active.begin();entry!=active.end();) {
                if (entry.value()->data(0,Qt::UserRole+2).toInt()<=minute) entry=active.erase(entry);
                else ++entry;
            }
            for (auto item:it.value()) active[item->data(0,Qt::UserRole+4).toString()]=item;
            QList<QPolygon> paths;
            for (auto item:active) {
                auto path=item->data(0,Qt::UserRole).value<QPolygon>();
                if (!paths.contains(path)) paths<<path;
            }
            const int score=paths.size()*100+active.size();
            if (score>best) { best=score; start=minute; }
        }
        groupStart->setTime(QTime(6,0).addSecs(start*60));
    }
}
