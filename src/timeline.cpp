#include "editor.h"
#include "routeplayer.h"
#include <QtWidgets>

namespace {
QString clockText(int minute)
{
    return QTime(6,0).addSecs(minute*60).toString("HH:mm");
}

class DayStrip : public QSlider {
public:
    struct Clip { int begin,end,path; QString text; bool absent,local=false; };
    std::function<void()> clicked;
    QVector<Clip> clips;
    int focus=-1;
    DayStrip():QSlider(Qt::Horizontal) {
        setRange(0,1440*25-1);
        setMouseTracking(true);
        setFixedHeight(72);
        setObjectName("dayStrip");
    }
    int active() const {
        for (int i=0;i<clips.size();++i)
            if (value()/25<clips[i].end) return i;
        return -1;
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#202c38"));
        auto x=[&](int n){return n*width()/1440;};
        p.setPen(QColor("#c6d4df"));
        for (int n=0;n<1440;n+=120) {
            p.drawText(x(n)+4,16,clockText(n));
            p.drawLine(x(n),20,x(n),25);
        }
        p.drawText(rect().adjusted(0,1,-4,0),Qt::AlignRight|Qt::AlignTop,clockText(1440));
        for (const auto &c:clips) {
            QRect box(x(c.begin),25,qMax(1,x(c.end)-x(c.begin)-1),height()-26);
            p.fillRect(box,c.path<0?QColor("#434b56"):c.absent?QColor("#746576"):
                       c.local?QColor("#087c74"):QColor("#435267"));
            p.save();
            p.setClipRect(box);
            p.setPen(c.local?Qt::white:QColor("#bfccd6"));
            p.drawText(box.left()+4,42,clockText(c.begin)+(c.path<0?"":"  #"+QString::number(c.path))+
                       (height()<65?"  "+c.text:QString()));
            if (height()>=65) p.drawText(box.left()+4,62,c.text);
            if (c.path==focus && focus>=0) p.fillRect(box.left(),26,box.width(),3,QColor("#73f0cc"));
            p.restore();
        }
        int at=value()*width()/(maximum()+1);
        p.setPen(QPen(QColor("#ffca57"),2));
        p.drawLine(at,20,at,height());
        p.fillRect(at-4,18,9,7,QColor("#ffca57"));
    }
    void mousePressEvent(QMouseEvent *e) override { seek(e); if (clicked) clicked(); }
    void mouseMoveEvent(QMouseEvent *e) override { seek(e); }
    void seek(QMouseEvent *e) {
        const int frame=qBound(0,int(qint64(e->pos().x())*(maximum()+1)/width()),maximum());
        if (e->buttons()&Qt::LeftButton) setValue(frame);
        for (const auto &c:clips) if (frame/25>=c.begin && frame/25<c.end) {
            setToolTip(clockText(c.begin)+" – "+clockText(c.end)+"   "+c.text+
                       (c.path<0?"":"   #"+QString::number(c.path)));
            break;
        }
    }
};
}

void Editor::clearTimeline()
{
    bottomTabs->setCurrentIndex(0);
    for (auto stack:{bottomViews,mapViews}) if (stack->count()>1) {
        auto page=stack->widget(1);
        stack->removeWidget(page);
        page->setParent(nullptr);
        page->deleteLater();
    }
}

void Editor::timeline()
{
    setScriptExpanded(false);
    auto item=routes->currentItem();
    if (bottomViews->count()>1) {
        if (bottomViews->widget(1)->property("map")==project.map.name &&
            (!item || bottomViews->widget(1)->property("actor")==item->data(0,Qt::UserRole+4))) {
            bottomTabs->setCurrentIndex(1);
            return;
        }
        clearTimeline();
    }
    QMap<QString,QTreeWidgetItem*> candidates;
    for (int i=0;i<routes->topLevelItemCount();++i) {
        auto row=routes->topLevelItem(i);
        auto actor=row->data(0,Qt::UserRole+4).toString();
        if (project.schedules.contains(actor) && !candidates.contains(actor)) candidates.insert(actor,row);
    }
    if (!item && !candidates.isEmpty()) item=candidates.first();
    if (project.schedules.isEmpty() || !closeRoute()) return;
    auto explicitActor=bottomTabs->property("requestedActor").toString();
    bottomTabs->setProperty("requestedActor",QVariant());
    if (!item && !project.schedules.contains(explicitActor)) {
        auto empty=new QWidget;
        empty->setObjectName("timelinePage");
        empty->setProperty("map",project.map.name);
        auto box=new QHBoxLayout(empty);
        box->addWidget(new QLabel(t("No scheduled visitors on this map")));
        auto actor=new QComboBox;
        for (auto it=project.schedules.cbegin();it!=project.schedules.cend();++it)
            actor->addItem(gameNames.actor(it.key()),it.key());
        auto add=new QPushButton(t("Add track"));
        box->addWidget(actor);
        box->addWidget(add);
        box->addStretch();
        connect(add,&QPushButton::clicked,empty,[=]{
            bottomTabs->setProperty("requestedActor",actor->currentData());
            clearTimeline();
            bottomTabs->setCurrentIndex(1);
        });
        auto image=new QLabel;
        image->setPixmap(QPixmap::fromImage(project.render(0)));
        auto scroll=new QScrollArea;
        scroll->setWidget(image);
        scroll->setAlignment(Qt::AlignCenter);
        bottomViews->addWidget(empty);
        mapViews->addWidget(scroll);
        bottomTabs->setCurrentIndex(1);
        return;
    }
    if (item) routes->setCurrentItem(item);
    const auto name=item?item->data(0,Qt::UserRole+4).toString():explicitActor;
    const auto npc=project.schedules.value(name);
    if (npc.tables.isEmpty()) return;
    struct Focus { QString actor; NpcSchedule data; };
    auto focus=std::make_shared<Focus>(Focus{name,npc});
    auto page=new QWidget;
    page->setObjectName("timelinePage");
    page->setProperty("actor",name);
    page->setProperty("map",project.map.name);
    auto box=new QVBoxLayout(page);
    auto heading=new QHBoxLayout;
    box->addLayout(heading);
    auto back=new QPushButton(t("Script"));
    auto title=new QLabel;
    auto who=new QLabel(gameNames.actor(focus->actor));
    who->setStyleSheet("font-size:16px;font-weight:600;");
    heading->addWidget(back);
    heading->addWidget(who);
    heading->addWidget(title,1);
    heading->addWidget(new QLabel(t("Estimated movement. Collisions and native conditions are not simulated.")));
    auto view=new QGraphicsView;
    view->setBackgroundBrush(QColor("#19252f"));
    view->setMinimumHeight(150);
    auto scene=new QGraphicsScene(view);
    view->setScene(scene);
    view->setObjectName("timelineMap");
    auto controls=new QHBoxLayout;
    box->addLayout(controls);
    auto table=new QComboBox;
    table->setObjectName("timelineTable");
    for (int i=0;i<focus->data.tables.size();++i) table->addItem(t("Schedules")+" #"+QString::number(i));
    table->setCurrentIndex(item?qMax(0,findChild<QComboBox*>("npcTables")->currentIndex()):0);
    auto play=new QPushButton(t("Play"));
    play->setObjectName("timelinePlay");
    play->setCheckable(true);
    auto loop=new QCheckBox(t("Loop"));
    loop->setChecked(true);
    auto rate=new QComboBox;
    for (int n:{1,5,15,30,60}) rate->addItem(QString::number(n)+"×",n);
    rate->setCurrentIndex(2);
    auto time=new QTimeEdit;
    time->setDisplayFormat("HH:mm");
    auto editDay=new QPushButton(t("Edit schedule"));
    auto editPath=new QPushButton(t("Edit route"));
    controls->addWidget(table);
    controls->addWidget(play);
    controls->addWidget(rate);
    controls->addWidget(loop);
    controls->addWidget(time);
    controls->addStretch();
    controls->addWidget(editDay);
    controls->addWidget(editPath);
    auto strip=new DayStrip;
    box->addWidget(strip);
    auto add=new QPushButton(t("Add track"));
    add->setObjectName("addTrack");
    auto lock=new QCheckBox(t("Lock map"));
    lock->setObjectName("lockMap");
    auto details=new QCheckBox(t("Details"));
    details->setChecked(false);
    controls->insertWidget(5,lock);
    controls->insertWidget(6,add);
    controls->insertWidget(7,details);
    auto tracks=new QScrollArea;
    tracks->setWidgetResizable(true);
    tracks->setFrameShape(QFrame::NoFrame);
    auto host=new QWidget;
    auto laneBox=new QVBoxLayout(host);
    laneBox->setContentsMargins(0,0,0,0);
    tracks->setWidget(host);
    tracks->hide();
    box->addWidget(tracks);
    auto resizeTracks=[=]{
        tracks->setVisible(laneBox->count()>0);
        tracks->setMaximumHeight(qMin(330,laneBox->count()*87));
    };
    auto bottom=new QSplitter(Qt::Horizontal);
    auto tree=[&](QStringList cols){
        auto w=new QTreeWidget;
        w->setRootIsDecorated(false);
        w->setAlternatingRowColors(true);
        w->setHeaderLabels(cols);
        w->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        bottom->addWidget(w);
        return w;
    };
    auto entries=tree({"#",t("Time"),t("Path"),t("Map")});
    auto paths=tree({t("Paths"),t("Map"),t("Used by schedules")});
    auto nodes=tree({"#","X","Y",t("Movement")});
    auto refs=tree({t("Schedules"),"#",t("Time")});
    paths->setObjectName("timelinePaths");
    refs->setObjectName("timelineRefs");
    box->addWidget(bottom,2);
    bottom->hide();
    strip->clicked=[=]{details->setChecked(true);};
    connect(details,&QCheckBox::toggled,bottom,&QWidget::setVisible);
    auto layoutId=[this](QString map){
        return map==npcMap?project.map.name:project.layoutForMap(map,fieldSeason()==3);
    };
    auto label=[=](QString map){
        auto id=layoutId(map);
        return map=="MAP_NONE"?t("Absent"):id.isEmpty()?map:gameNames.layout(id,t);
    };
    auto refreshPaths=[=]{
        paths->clear();
        for (int i=0;i<focus->data.paths.size();++i) {
            const auto &r=focus->data.paths.at(i);
            new QTreeWidgetItem(paths,{QString::number(i),label(r.map),r.route.references.isEmpty()?
                    t("Unreferenced"):QString::number(r.route.references.size())});
        }
    };
    refreshPaths();
    auto inspect=[=](int id){
        strip->focus=id;
        strip->update();
        nodes->clear(); refs->clear();
        paths->setCurrentItem(paths->topLevelItem(id));
        editPath->setEnabled(id>=0 && focus->data.paths.at(id).map!="MAP_NONE");
        if (id<0) return;
        const auto &r=focus->data.paths.at(id).route;
        const auto points=r.path();
        for (int i=0;i<points.size();++i) {
            const auto text=!i?t("Start"):r.speed?t("Speed")+" "+QString::number(r.parameter(i))+
                " · "+t("Wait %1 f").arg(r.waitFrames(i)):"+"+QString::number(r.parameter(i))+" "+t("Minutes");
            new QTreeWidgetItem(nodes,{i?QString::number(i-1):"—",QString::number(points[i].x()),QString::number(points[i].y()),text});
        }
        for (int i=0;i<focus->data.tables.size();++i) for (int j=0;j<focus->data.tables[i].size();++j) {
            const auto &e=focus->data.tables[i][j];
            if (e.path==id) new QTreeWidgetItem(refs,{QString::number(i),QString::number(j),clockText(e.minute)});
        }
    };
    auto timer=new QTimer(page);
    timer->setInterval(40);
    struct State { int current=-1; QGraphicsPixmapItem *sprite=nullptr; QString layout; Project preview; };
    auto state=std::make_shared<State>();
    state->preview=project;
    auto sprite=[=](QString actor,const NpcSchedule::Path &record,int begin,QGraphicsPixmapItem *object){
        const auto &r=record.route;
        const auto elapsed=strip->value()-begin*25;
        const auto duration=r.duration();
        const auto sample=r.frameAt(r.speed && duration?elapsed%duration:elapsed);
        const auto pos=sample.node?sample.position.toPoint():r.path().last();
        const int facing=sample.node?sample.facing:duration?r.frameAt(duration-1).facing:record.facing;
        const auto frames=actors.walking.value(actor).value(facing);
        const auto image=sample.node && !sample.waiting && !frames.isEmpty()?frames.at(elapsed/7%frames.size()):actors.frames.value(actor).value(facing);
        object->setPixmap(QPixmap::fromImage(image));
        object->setPos(pos-QPoint(48,64));
        object->setZValue(2);
        if (actor==focus->actor && object==state->sprite) {
            view->centerOn(pos);
            page->setProperty("positionPixels",pos);
            if (strip->focus==strip->clips.at(state->current).path)
                nodes->setCurrentItem(nodes->topLevelItem(sample.node?sample.node:nodes->topLevelItemCount()-1));
        }
    };
    auto draw=[=]{
        const int index=strip->active();
        if (index<0) return;
        const auto clip=strip->clips.at(index);
        QSignalBlocker guard(time);
        time->setTime(QTime(6,0).addSecs(strip->value()/25*60));
        if (state->current!=index) {
            state->current=index;
            scene->clear();
            state->sprite=nullptr;
            inspect(clip.path);
            entries->setCurrentItem(entries->topLevelItem(index));
            title->setText(clockText(clip.begin)+" – "+clockText(clip.end)+"   "+clip.text+
                           (clip.path>=0?"   #"+QString::number(clip.path):QString()));
            const auto actorMap=clip.path<0 || clip.absent?QString():layoutId(focus->data.paths.at(clip.path).map);
            const auto id=lock->isChecked()?lock->property("layoutId").toString():actorMap;
            page->setProperty("layoutId",id);
            if (id.isEmpty()) {
                auto text=scene->addText(clip.text);
                text->setDefaultTextColor(Qt::white);
                view->setSceneRect(text->boundingRect());
            } else try {
                auto &preview=state->preview;
                if (id!=state->layout) { preview.load(id); state->layout=id; }
                scene->addPixmap(QPixmap::fromImage(preview.render(0)));
                view->setSceneRect(0,0,preview.map.width*8,preview.map.height*8);
                if (actorMap==id) {
                const auto points=focus->data.paths.at(clip.path).route.path();
                QPainterPath line(points.first());
                for (int i=1;i<points.size();++i) line.lineTo(points[i]);
                scene->addPath(line,QPen(QColor("#143440"),4));
                scene->addPath(line,QPen(QColor("#ffdf56"),2));
                state->sprite=scene->addPixmap(QPixmap());
                } else view->centerOn(view->sceneRect().center());
            } catch (const std::exception &e) { title->setText(QString::fromUtf8(e.what())); }
            view->resetTransform();
            view->scale(2,2);
        }
        int visible=0;
        if (state->sprite && clip.path>=0) {
            sprite(focus->actor,focus->data.paths.at(clip.path),clip.begin,state->sprite);
            ++visible;
        }
        for (auto obj:scene->items()) if (obj->data(0).toBool()) delete obj;
        for (int i=0;i<laneBox->count();++i) {
            auto lane=laneBox->itemAt(i)->widget();
            auto line=static_cast<DayStrip*>(lane->findChild<QSlider*>());
            QSignalBlocker guard(line);
            line->setValue(strip->value());
            if (line->active()<0) continue;
            const auto c=line->clips.at(line->active());
            auto status=lane->findChild<QLabel*>("destination");
            status->setText(c.text);
            if (c.absent || !state->layout.size() || page->property("layoutId").toString().isEmpty()) continue;
            const auto actor=lane->findChild<QComboBox*>("trackActor")->currentData().toString();
            const auto data=project.schedules.value(actor);
            const auto &p=data.paths.at(c.path);
            if (layoutId(p.map)!=state->layout) continue;
            auto object=scene->addPixmap(QPixmap());
            object->setData(0,true);
            sprite(actor,p,c.begin,object);
            ++visible;
        }
        page->setProperty("visibleCount",visible);
    };
    auto load=[=]{
        state->current=-1;
        entries->clear();
        strip->clips.clear();
        const auto &rows=focus->data.tables.at(table->currentIndex());
        if (rows.first().minute) strip->clips.append({0,rows.first().minute,-1,t("No entry"),true});
        for (int i=0;i<rows.size();++i) {
            const auto &row=rows[i];
            const auto &p=focus->data.paths.at(row.path);
            strip->clips.append({row.minute,i+1<rows.size()?rows[i+1].minute:1440,row.path,label(p.map),p.map=="MAP_NONE",p.map==npcMap});
        }
        int i=0;
        for (const auto &clip:std::as_const(strip->clips))
            new QTreeWidgetItem(entries,{clip.path<0?"—":QString::number(i++),clockText(clip.begin)+"–"+clockText(clip.end),
                                         clip.path<0?"—":"#"+QString::number(clip.path),clip.text});
        draw();
    };
    connect(lock,&QCheckBox::toggled,page,[=](bool on){
        if (on) {
            const auto id=page->property("layoutId").toString();
            lock->setProperty("layoutId",id.isEmpty()?project.map.name:id);
        }
        state->current=-1;
        draw();
    });
    connect(add,&QPushButton::clicked,page,[=]{
        auto lane=new QWidget;
        auto form=new QVBoxLayout(lane);
        form->setContentsMargins(0,0,0,0);
        auto row=new QHBoxLayout;
        form->addLayout(row);
        auto actor=new QComboBox;
        actor->setObjectName("trackActor");
        for (const auto &a:project.schedules.keys()) actor->addItem(gameNames.actor(a),a);
        auto plan=new QComboBox;
        plan->setObjectName("trackTable");
        auto destination=new QLabel;
        destination->setObjectName("destination");
        auto follow=new QPushButton(t("Follow"));
        follow->setObjectName("followTrack");
        auto remove=new QPushButton("×");
        row->addWidget(actor); row->addWidget(plan); row->addWidget(destination,1);
        row->addWidget(follow); row->addWidget(remove);
        auto line=new DayStrip;
        line->setFixedHeight(51);
        form->addWidget(line);
        auto fill=[=]{
            const auto data=project.schedules.value(actor->currentData().toString());
            if (plan->currentIndex()<0) return;
            const auto &rows=data.tables.at(plan->currentIndex());
            line->clips.clear();
            if (rows.first().minute) line->clips.append({0,rows.first().minute,-1,t("No entry"),true});
            for (int j=0;j<rows.size();++j) {
                const auto &r=rows[j];
                const auto map=data.paths.at(r.path).map;
                line->clips.append({r.minute,j+1<rows.size()?rows[j+1].minute:1440,r.path,label(map),map=="MAP_NONE",map==npcMap});
            }
            line->update();
            draw();
        };
        auto actorChanged=[=]{
            QSignalBlocker guard(plan);
            plan->clear();
            const auto data=project.schedules.value(actor->currentData().toString());
            for (int i=0;i<data.tables.size();++i) plan->addItem(t("Schedules")+" #"+QString::number(i));
            fill();
        };
        connect(actor,&QComboBox::currentIndexChanged,lane,actorChanged);
        connect(plan,&QComboBox::currentIndexChanged,lane,fill);
        connect(remove,&QPushButton::clicked,lane,[=]{laneBox->removeWidget(lane);lane->deleteLater();resizeTracks();draw();});
        connect(line,&QSlider::valueChanged,lane,[=](int frame){strip->setValue(frame);});
        connect(follow,&QPushButton::clicked,lane,[=]{
            const auto previous=focus->actor;
            const int old=table->currentIndex(),pick=plan->currentIndex();
            focus->actor=actor->currentData().toString();
            page->setProperty("actor",focus->actor);
            focus->data=project.schedules.value(focus->actor);
            who->setText(gameNames.actor(focus->actor));
            QSignalBlocker guard(table);
            table->clear();
            for (int i=0;i<focus->data.tables.size();++i) table->addItem(t("Schedules")+" #"+QString::number(i));
            table->setCurrentIndex(pick);
            refreshPaths();
            load();
            actor->setCurrentIndex(actor->findData(previous));
            plan->setCurrentIndex(old);
            details->setChecked(true);
        });
        line->clicked=[=]{follow->click();};
        laneBox->addWidget(lane);
        resizeTracks();
        actorChanged();
    });
    connect(table,&QComboBox::currentIndexChanged,page,load);
    connect(strip,&QSlider::valueChanged,page,draw);
    connect(time,&QTimeEdit::timeChanged,page,[=](QTime v){strip->setValue((QTime(6,0).secsTo(v)/60+1440)%1440*25);});
    connect(play,&QPushButton::toggled,page,[=](bool on){
        play->setText(t(on?"Pause":"Play"));
        if (on) timer->start(); else timer->stop();
    });
    connect(timer,&QTimer::timeout,page,[=]{
        int frame=strip->value()+rate->currentData().toInt();
        if (frame>strip->maximum()) {
            if (loop->isChecked()) frame%=strip->maximum()+1;
            else play->setChecked(false);
        }
        strip->setValue(frame);
    });
    connect(entries,&QTreeWidget::itemClicked,page,[=](QTreeWidgetItem *row){
        play->setChecked(false);
        const auto clip=strip->clips.at(entries->indexOfTopLevelItem(row));
        strip->setValue(clip.begin*25);
        inspect(clip.path);
    });
    connect(paths,&QTreeWidget::itemClicked,page,[=](QTreeWidgetItem *row){
        play->setChecked(false);
        inspect(paths->indexOfTopLevelItem(row));
    });
    connect(refs,&QTreeWidget::itemClicked,page,[=](QTreeWidgetItem *row){
        const int s=row->text(0).toInt(),i=row->text(1).toInt();
        play->setChecked(false);
        table->setCurrentIndex(s);
        strip->setValue(focus->data.tables.at(s).at(i).minute*25);
    });
    connect(back,&QPushButton::clicked,page,[=]{bottomTabs->setCurrentIndex(0);});
    connect(editDay,&QPushButton::clicked,page,[=]{
        play->setChecked(false);
        auto row=entries->currentItem();
        editScheduleFor(focus->actor,table->currentIndex(),row?row->text(0).toInt():0);
    });
    connect(editPath,&QPushButton::clicked,page,[=]{
        const int id=strip->focus;
        if (id<0) return;
        const auto &p=focus->data.paths.at(id);
        const auto layout=layoutId(p.map);
        const int minute=strip->clips.at(strip->active()).begin;
        bottomTabs->setCurrentIndex(0);
        if (layout.isEmpty() || (layout!=project.map.name && !navigate(layout))) return;
        QTreeWidgetItem selected({gameNames.actor(focus->actor)+" #"+QString::number(id)});
        selected.setData(0,Qt::UserRole,QVariant::fromValue(p.route.path()));
        selected.setData(0,Qt::UserRole+1,minute);
        selected.setData(0,Qt::UserRole+4,focus->actor);
        selected.setData(0,Qt::UserRole+5,p.facing);
        selected.setData(0,Qt::UserRole+6,id);
        selected.setData(0,Qt::UserRole+8,QVariant::fromValue(p.route));
        openRouteItem(&selected);
    });
    mainPlayer->pause();
    bottomViews->addWidget(page);
    mapViews->addWidget(view);
    scriptDock->show();
    bottomTabs->setCurrentIndex(1);
    strip->setValue(item?item->data(0,Qt::UserRole+1).toInt()*25:0);
    load();
    for (auto it=candidates.cbegin();it!=candidates.cend();++it) {
        if (it.key()==name) continue;
        add->click();
        auto lane=laneBox->itemAt(laneBox->count()-1)->widget();
        auto actor=lane->findChild<QComboBox*>("trackActor");
        actor->setCurrentIndex(actor->findData(it.key()));
        lane->findChild<QComboBox*>("trackTable")->setCurrentIndex(
            it.value()->data(0,Qt::UserRole+10).toStringList().value(0).toInt());
    }
    auto searchNpc=new QLineEdit;
    searchNpc->setObjectName("trackSearch");
    searchNpc->setPlaceholderText(t("Find by name or ID"));
    searchNpc->setMaximumWidth(185);
    controls->insertWidget(5,searchNpc);
    auto here=new QCheckBox(t("Here now"));
    controls->insertWidget(6,here);
    auto filter=[=]{
        const auto key=searchNpc->text().trimmed();
        for (int i=0;i<laneBox->count();++i) {
            auto lane=laneBox->itemAt(i)->widget();
            auto actor=lane->findChild<QComboBox*>("trackActor");
            auto line=static_cast<DayStrip*>(lane->findChild<QSlider*>());
            lane->setVisible((actor->currentText()+" "+actor->currentData().toString()).contains(key,Qt::CaseInsensitive) &&
                             (!here->isChecked() || (line->active()>=0 && line->clips.at(line->active()).local)));
        }
    };
    connect(searchNpc,&QLineEdit::textChanged,page,filter);
    connect(here,&QCheckBox::toggled,page,filter);
    connect(strip,&QSlider::valueChanged,page,filter);
    auto jump=new QPushButton(t("Locate"));
    controls->insertWidget(4,jump);
    connect(jump,&QPushButton::clicked,page,[=]{
        const auto name=page->property("layoutId").toString();
        const auto point=page->property("positionPixels").toPoint();
        if (name.isEmpty()) return;
        bottomTabs->setCurrentIndex(0);
        if (navigate(name,true,true)) centerAt(point/8);
    });
    if (!item) {
        lock->setProperty("layoutId",project.map.name);
        QSignalBlocker guard(lock);
        lock->setChecked(true);
        state->current=-1;
        draw();
    }
}
