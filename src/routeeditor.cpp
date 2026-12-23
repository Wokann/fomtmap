#include "editor.h"
#include "routeplayer.h"
#include "scheduleroute.h"
#include <QtWidgets>

namespace {
class RouteView final : public QGraphicsView
{
public:
    QPolygon path;
    int selected=0;
    std::function<void(int)> select;
    std::function<void(QPoint)> change;
    std::function<void()> commit;
    QPointF marker;
    bool playing=false,drawMode=false;
    std::function<void(const QPolygon &)> applyStroke;
    std::function<void(int,QPoint)> contextMenu;
    QStringList labels;
    QString countdown;
    QVector<QList<QImage>> walking;
    QList<QImage> idle;
    int facing=0,phase=0;
    std::function<void(QPoint)> insert;

    RouteView()
    {
        setScene(new QGraphicsScene(this));
        setMouseTracking(true);
        setTransformationAnchor(AnchorUnderMouse);
        scale(2,2);
    }

protected:
    void drawForeground(QPainter *painter,const QRectF &) override
    {
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(QColor("#43244f"),4));
        painter->drawPolyline(path);
        painter->setPen(QPen(QColor("#ffe46a"),2));
        painter->drawPolyline(path);
        for (int index=1;index<path.size();++index) {
            QLineF segment(path[index-1],path[index]);
            if (segment.length()<14) continue;
            painter->save();
            painter->translate(segment.center());
            painter->rotate(-segment.angle());
            painter->setBrush(QColor("#ffe46a"));
            painter->setPen(QPen(QColor("#43244f"),1));
            painter->drawPolygon(QPolygon() << QPoint(4,0) << QPoint(-3,-3) << QPoint(-3,3));
            painter->restore();
        }
        auto font=painter->font();
        font.setPixelSize(7);
        font.setBold(true);
        painter->setFont(font);
        for (int index=0;index<path.size();++index) {
            painter->setBrush(index==selected?QColor("#bc4118"):QColor("#13594f"));
            painter->setPen(QPen(Qt::white,1));
            painter->drawEllipse(path[index],6,6);
            painter->drawText(QRect(path[index]-QPoint(6,6),QSize(12,12)),Qt::AlignCenter,QString::number(index));
        }
        if (!stroke.isEmpty()) {
            painter->setPen(QPen(QColor("#11394b"),4));
            painter->drawPolyline(stroke);
            painter->setPen(QPen(QColor("#56ffeb"),2,Qt::DashLine));
            painter->drawPolyline(stroke);
            painter->setPen(QPen(QColor("#11394b"),1));
            painter->setBrush(QColor("#56ffeb"));
            for (const auto &point:stroke) painter->drawEllipse(point,3,3);
        }
        auto badge=[&](QPointF point,const QString &text,QColor color){
            if (text.isEmpty()) return;
            painter->save();
            const auto at=painter->worldTransform().map(point);
            painter->resetTransform();
            painter->setFont(this->font());
            QRect box=painter->fontMetrics().boundingRect(text).adjusted(-6,-3,6,3);
            box.moveCenter(at.toPoint());
            painter->setBrush(color);
            painter->setPen(Qt::NoPen);
            painter->drawRoundedRect(box,5,5);
            painter->setPen(Qt::white);
            painter->drawText(box,Qt::AlignCenter,text);
            painter->restore();
        };
        for (int node=1;node<labels.size();++node)
            badge(path[node]+QPoint(0,14),labels[node],QColor("#944411"));
        if (playing) {
            const auto frames=walking.value(facing);
            const auto sprite=(!countdown.isEmpty() || frames.isEmpty())?idle.value(facing):frames.at(phase%frames.size());
            if (!sprite.isNull()) {
                painter->setRenderHint(QPainter::SmoothPixmapTransform,false);
                painter->setPen(Qt::NoPen);
                painter->setBrush(QColor(0,0,0,85));
                painter->drawEllipse(marker,8.0,2.5);
                painter->drawImage(marker.toPoint()-QPoint(48,64),sprite);
            } else {
                painter->setPen(QPen(Qt::white,1.5));
                painter->setBrush(QColor("#e12c68"));
                painter->drawEllipse(marker,4.0,4.0);
            }
            badge(marker-QPointF(0,36),countdown,QColor("#963413"));
        }
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (!drawMode && event->button()==Qt::LeftButton) {
            moving=false;
            insert(mapToScene(event->pos()).toPoint());
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        const auto point=mapToScene(event->pos()).toPoint();
        const int hit=nodeAt(event->pos());
        if (event->button()==Qt::RightButton) {
            if (!stroke.isEmpty()) cancelStroke();
            else contextMenu(hit,point);
            return;
        }
        if (event->button()==Qt::MiddleButton) {
            panning=true;
            lastPan=event->pos();
            viewport()->setCursor(Qt::ClosedHandCursor);
            return;
        }
        if (event->button()!=Qt::LeftButton) return;
        if (hit>=0) select(hit);
        if (drawMode && !(event->modifiers()&Qt::ControlModifier)) {
            select(selected);
            pressedAt=event->pos();
            startedOnNode=hit>=0;
            samples<<path[selected];
            stroke=samples;
            if (hit<0) extend(point);
            else viewport()->update();
        } else if (hit>=0) moving=true;
        else {
            panning=true;
            lastPan=event->pos();
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        const auto point=mapToScene(event->pos()).toPoint();
        if (panning) {
            const auto delta=lastPan-event->pos();
            lastPan=event->pos();
            horizontalScrollBar()->setValue(horizontalScrollBar()->value()+delta.x());
            verticalScrollBar()->setValue(verticalScrollBar()->value()+delta.y());
        } else if (moving) change(point);
        else if (!stroke.isEmpty()) extend(point);
        else viewport()->setCursor(nodeAt(event->pos())>=0?Qt::PointingHandCursor:
            drawMode?Qt::CrossCursor:Qt::OpenHandCursor);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (panning) {
            panning=false;
            viewport()->unsetCursor();
        }
        if (event->button()!=Qt::LeftButton) return;
        if (moving) {
            moving=false;
            commit();
        } else if (!stroke.isEmpty()) {
            extend(mapToScene(event->pos()).toPoint());
            const auto line=stroke;
            cancelStroke();
            if (line.size()>1) applyStroke(line);
        }
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key()==Qt::Key_Escape && !stroke.isEmpty()) {
            cancelStroke();
            return;
        }
        QGraphicsView::keyPressEvent(event);
    }

    void focusOutEvent(QFocusEvent *event) override
    {
        cancelStroke();
        panning=false;
        if (moving) { moving=false; commit(); }
        QGraphicsView::focusOutEvent(event);
    }

    void wheelEvent(QWheelEvent *event) override
    {
        const double factor=event->angleDelta().y()>0?1.25:0.8;
        const double next=transform().m11()*factor;
        if (next>=0.5 && next<=6) scale(factor,factor);
        event->accept();
    }

private:
    bool moving=false,panning=false;
    QPoint lastPan;
    QPolygon stroke,samples;
    QPoint pressedAt;
    bool startedOnNode=false;
    int nodeAt(QPoint pixel) const
    {
        int hit=-1;
        double nearest=qMax(8.0,7*transform().m11());
        for (int index=0;index<path.size();++index) {
            const auto distance=QLineF(pixel,mapFromScene(path[index])).length();
            if (distance<nearest || (distance==nearest && index==selected)) {
                nearest=distance;
                hit=index;
            }
        }
        return hit;
    }

    void cancelStroke()
    {
        samples.clear();
        stroke.clear();
        viewport()->update();
    }

    void extend(QPoint point)
    {
        const int tolerance=qBound(3,qRound(12/transform().m11()),12);
        if (startedOnNode && samples.size()==1 &&
            (mapFromScene(point)-pressedAt).manhattanLength()<QApplication::startDragDistance()) return;
        if (point==samples.last()) return;
        samples<<point;
        QPolygon simplified;
        simplified<<samples.first();
        QList<QPair<int,int>> ranges{{0,int(samples.size()-1)}};
        while (!ranges.isEmpty()) {
            const auto [first,last]=ranges.takeLast();
            const QPointF start=samples[first],delta=QPointF(samples[last])-start;
            const double lengthSquared=QPointF::dotProduct(delta,delta);
            double maximum=tolerance*tolerance;
            int turn=-1;
            for (int index=first+1;index<last;++index) {
                const QPointF relative=QPointF(samples[index])-start;
                const double ratio=lengthSquared?qBound(0.0,QPointF::dotProduct(relative,delta)/lengthSquared,1.0):0;
                const auto offset=relative-ratio*delta;
                const double deviation=QPointF::dotProduct(offset,offset);
                if (deviation>maximum) { maximum=deviation;turn=index; }
            }
            if (turn<0) simplified<<samples[last];
            else {
                ranges.append({turn,last});
                ranges.append({first,turn});
            }
        }
        stroke.clear();
        stroke<<simplified.first();
        auto append=[&](QPoint target){
            const auto change=target-stroke.last();
            if (change.manhattanLength()<tolerance) return;
            if (stroke.size()>1) {
                const auto previous=stroke.last()-stroke[stroke.size()-2];
                if (QPointF::dotProduct(previous,change)>0) stroke.removeLast();
            }
            stroke<<target;
        };
        for (int index=1;index<simplified.size();++index) {
            const auto target=simplified[index];
            const auto delta=target-stroke.last();
            const auto origin=stroke.last();
            if (qAbs(delta.x())>=qAbs(delta.y())) {
                append({target.x(),origin.y()});
                append({stroke.last().x(),target.y()});
            } else {
                append({origin.x(),target.y()});
                append({target.x(),stroke.last().y()});
            }
        }
        viewport()->update();
    }
};

struct RouteSession {
    struct Snapshot { ScheduleRoute data; int node; };
    ScheduleRoute route;
    QVector<Snapshot> history;
    int position=0;
};
}

bool Editor::closeRoute(bool force)
{
    auto panel=routePage->findChild<QWidget*>("routeEditorPage");
    if (!panel) return true;
    if (!force && panel->findChild<QPushButton*>("saveRoute")->isEnabled() &&
        QMessageBox::question(this,t("Unsaved changes"),t("Discard route changes?"),
            QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Discard) return false;
    pages->setCurrentIndex(0);
    pages->setTabText(1,t("Edit route"));
    panel->setObjectName({});
    routePage->layout()->removeWidget(panel);
    pages->tabBar()->hide();
    panel->hide();
    panel->setParent(nullptr);
    panel->deleteLater();
    pages->setTabEnabled(1,routes->currentItem() && !routes->currentItem()->isHidden());
    return true;
}

QWidget *Editor::scheduleBrowser()
{
    auto tabs=new QTabWidget;
    tabs->setObjectName("scheduleBrowser");
    tabs->hide();
    auto makePage=[&](QString label){
        auto page=new QWidget;
        tabs->addTab(page,t(label));
        auto layout=new QVBoxLayout(page);
        layout->setContentsMargins(3,4,3,4);
        layout->setSpacing(3);
        return layout;
    };
    auto day=makePage("Schedules"),path=makePage("Paths");
    auto tables=new QComboBox;
    auto paths=new QComboBox;
    tables->setObjectName("npcTables");
    paths->setObjectName("npcPaths");
    for (auto combo:{tables,paths}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(12);
        combo->setMaxVisibleItems(18);
    }
    day->addWidget(tables);
    path->addWidget(paths);
    auto tree=[](QStringList columns){
        auto view=new QTreeWidget;
        view->setRootIsDecorated(false);
        view->setAlternatingRowColors(true);
        view->setHeaderLabels(columns);
        view->setMinimumHeight(55);
        view->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        return view;
    };
    auto entries=tree({"#",t("Time"),t("Path"),t("Map")});
    auto points=tree({"#","X","Y",t("Movement")});
    auto refs=tree({t("Schedules"),"#",t("Time")});
    translations.append([=]{
        tabs->setTabText(0,t("Schedules"));
        tabs->setTabText(1,t("Paths"));
        entries->setHeaderLabels({"#",t("Time"),t("Path"),t("Map")});
        points->setHeaderLabels({"#","X","Y",t("Movement")});
        refs->setHeaderLabels({t("Schedules"),"#",t("Time")});
    });
    entries->setObjectName("npcEntries");
    points->setObjectName("npcPoints");
    refs->setObjectName("npcReferencesList");
    day->addWidget(entries);
    auto split=new QSplitter(Qt::Vertical);
    split->addWidget(points);
    auto lower=new QWidget;
    auto box=new QVBoxLayout(lower);
    box->setContentsMargins(0,0,0,0);
    auto usage=new QLabel;
    box->addWidget(usage);
    box->addWidget(refs);
    split->addWidget(lower);
    path->addWidget(split);
    auto clock=[](int n){return QTime(6,0).addSecs(n*60).toString("HH:mm");};
    auto npc=[=]{return project.schedules.value(tabs->property("actor").toString());};
    auto location=[=](QString token){
        const auto id=project.layoutForMap(token,false);
        return id.isEmpty()?token:gameNames.layout(id,t);
    };
    auto showDay=[=]{
        entries->clear();
        const auto data=npc();
        const int id=tables->currentIndex();
        if (id<0 || id>=data.tables.size()) return;
        const auto &rows=data.tables.at(id);
        for (int i=0;i<rows.size();++i) {
            const auto &r=rows.at(i);
            const auto token=data.paths.at(r.path).map;
            auto row=new QTreeWidgetItem(entries,{QString::number(i),clock(r.minute),"#"+QString::number(r.path),location(token)});
            row->setData(0,Qt::UserRole,r.path);
            row->setToolTip(3,token);
        }
    };
    auto showPath=[=]{
        points->clear();
        refs->clear();
        const int id=paths->currentIndex();
        const auto data=npc();
        if (id<0 || id>=data.paths.size()) return;
        const auto &record=data.paths.at(id);
        const auto &route=record.route;
        const auto line=route.path();
        paths->setToolTip(record.map);
        for (int i=0;i<line.size();++i) {
            auto label=t("Start");
            if (i) label=route.detail(i)+" · "+(route.speed?t("Speed")+" "+QString::number(route.parameter(i))+
                " · "+t("Wait %1 f").arg(route.waitFrames(i)):"+"+QString::number(route.parameter(i))+" "+t("Minutes"));
            auto point=new QTreeWidgetItem(points,{i?QString::number(i-1):"—",QString::number(line[i].x()),
                                                   QString::number(line[i].y()),label});
            point->setToolTip(3,label);
        }
        for (int s=0;s<data.tables.size();++s) {
            const auto &rows=data.tables.at(s);
            for (int i=0;i<rows.size();++i) if (rows[i].path==id)
                new QTreeWidgetItem(refs,{"#"+QString::number(s),QString::number(i),clock(rows[i].minute)});
        }
        const auto count=refs->topLevelItemCount();
        usage->setText(count?t("Used by schedules")+" · "+QString::number(count):t("Unreferenced"));
        usage->setToolTip(count>1?t("Shared route warning"):QString());
        refs->setVisible(count>0);
    };
    connect(tables,&QComboBox::currentIndexChanged,tabs,showDay);
    connect(paths,&QComboBox::currentIndexChanged,tabs,showPath);
    connect(entries,&QTreeWidget::itemClicked,tabs,[=](QTreeWidgetItem *row){
        paths->setCurrentIndex(row->data(0,Qt::UserRole).toInt());
        tabs->setCurrentIndex(1);
    });
    connect(refs,&QTreeWidget::itemClicked,tabs,[=](QTreeWidgetItem *row){
        tables->setCurrentIndex(row->text(0).mid(1).toInt());
        tabs->setCurrentIndex(0);
        entries->setCurrentItem(entries->topLevelItem(row->text(1).toInt()));
        entries->scrollToItem(entries->currentItem());
    });
    connect(routes,&QTreeWidget::currentItemChanged,tabs,[=](QTreeWidgetItem *item){
        const auto name=item?item->data(0,Qt::UserRole+4).toString():QString();
        tabs->setVisible(project.schedules.contains(name));
        if (!project.schedules.contains(name)) return;
        tabs->setProperty("actor",name);
        const auto data=npc();
        QSignalBlocker a(tables),b(paths);
        tables->clear();
        paths->clear();
        for (int i=0;i<data.tables.size();++i)
            tables->addItem(gameNames.actor(name)+" · "+t("Schedules")+" #"+QString::number(i));
        for (int i=0;i<data.paths.size();++i) {
            const auto &p=data.paths.at(i);
            paths->addItem(gameNames.actor(name)+" · #"+QString::number(i)+" · "+location(p.map)+
                           (p.route.references.isEmpty()?" · "+t("Unreferenced"):QString()));
        }
        const auto available=item->data(0,Qt::UserRole+10).toStringList();
        const auto active=data.choices.value(date.choice(name));
        tables->setCurrentIndex((filterNpcDate() && available.contains(active)?active:available.value(0)).toInt());
        paths->setCurrentIndex(item->data(0,Qt::UserRole+6).toInt());
        showDay();
        showPath();
        for (int i=0;i<entries->topLevelItemCount();++i)
            if (entries->topLevelItem(i)->text(1)==clock(item->data(0,Qt::UserRole+1).toInt()))
                entries->setCurrentItem(entries->topLevelItem(i));
    });
    return tabs;
}

void Editor::editSchedule()
{
    const auto item=routes->currentItem();
    if (!item || !closeRoute()) return;
    const auto name=item->data(0,Qt::UserRole+4).toString();
    const auto npc=project.schedules.value(name);
    if (npc.tables.isEmpty()) return;
    QDialog dialog(this);
    dialog.setWindowTitle(gameNames.actor(name)+" · "+t("Edit schedule"));
    QFormLayout form(&dialog);
    form.addRow(new QLabel("data/npcs/"+name+(npc.merged?"/schedule.json\n":"/schedules.json\n")+npc.selector));
    QComboBox table,entry,path;
    QTimeEdit time;
    time.setDisplayFormat("HH:mm");
    QLabel source;
    for (int i=0;i<npc.tables.size();++i) {
        QStringList keys;
        for (int c=0;c<npc.choices.size();++c)
            if (npc.choices[c]==QString::number(i)) keys<<QString::number(c);
        table.addItem("#"+QString::number(i)+"  ←  choices ["+keys.join(", ")+"]");
    }
    for (int i=0;i<npc.paths.size();++i)
        path.addItem("#"+QString::number(i)+"  "+npc.paths[i].map);
    auto clock=[](int minute){return QTime(6,0).addSecs(minute*60);};
    auto select=[&]{
        const auto &rows=npc.tables.at(table.currentIndex());
        if (entry.currentIndex()<0) return;
        const auto &row=rows.at(entry.currentIndex());
        time.setTime(clock(row.minute));
        path.setCurrentIndex(row.path);
        source.setText("minute · "+(row.region.isEmpty()?t("All regions"):row.region)+"   /   path · "+t("All regions"));
    };
    auto fill=[&]{
        QSignalBlocker guard(entry);
        entry.clear();
        const auto &rows=npc.tables.at(table.currentIndex());
        for (int i=0;i<rows.size();++i) {
            const auto &row=rows[i];
            entry.addItem(QString("#%1  %2   →   #%3").arg(i).arg(clock(row.minute).toString("HH:mm")).arg(row.path));
            if (row.path==item->data(0,Qt::UserRole+6).toInt() && row.minute==item->data(0,Qt::UserRole+1).toInt())
                entry.setCurrentIndex(i);
        }
        select();
    };
    form.addRow("schedules",&table);
    form.addRow("entries",&entry);
    form.addRow(t("Time"),&time);
    form.addRow("path",&path);
    form.addRow(&source);
    QLabel refs;
    refs.setWordWrap(true);
    refs.setMaximumWidth(480);
    QListWidget points;
    points.setObjectName("schedulePoints");
    form.addRow(&refs);
    form.addRow(&points);
    auto inspect=[&]{
        const auto &route=npc.paths.at(path.currentIndex()).route;
        refs.setText(t("Used by schedules")+" · "+route.references.join(", ")+
                     (route.references.size()>1?"\n"+t("Shared route warning"):QString()));
        points.clear();
        const auto line=route.path();
        for (int i=0;i<line.size();++i) {
            QString label=i?QString("#%1").arg(i-1):"startPixels";
            label+=QString("   (%1, %2)").arg(line[i].x()).arg(line[i].y());
            if (i) label+="   "+route.detail(i);
            points.addItem(label);
        }
        points.setCurrentRow(0);
    };
    connect(&path,&QComboBox::currentIndexChanged,&dialog,inspect);
    inspect();
    table.setCurrentIndex(item->data(0,Qt::UserRole+10).toStringList().value(0).toInt());
    connect(&table,&QComboBox::currentIndexChanged,&dialog,fill);
    connect(&entry,&QComboBox::currentIndexChanged,&dialog,select);
    fill();
    if (auto browser=findChild<QTabWidget*>("scheduleBrowser")) {
        table.setCurrentIndex(browser->findChild<QComboBox*>("npcTables")->currentIndex());
        auto displayed=browser->findChild<QTreeWidget*>("npcEntries");
        if (displayed->currentItem()) entry.setCurrentIndex(displayed->indexOfTopLevelItem(displayed->currentItem()));
        if (browser->currentIndex()==1) path.setCurrentIndex(browser->findChild<QComboBox*>("npcPaths")->currentIndex());
    }
    QDialogButtonBox buttons(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(&points,&QListWidget::itemDoubleClicked,&dialog,[&]{dialog.done(2);});
    auto jump=buttons.addButton(t("Edit route"),QDialogButtonBox::ActionRole);
    connect(jump,&QPushButton::clicked,&dialog,[&]{dialog.done(2);});
    if (npc.merged) {
        auto actions=new QMenu(&dialog);
        auto manage=buttons.addButton(t("Manage"),QDialogButtonBox::ActionRole);
        manage->setMenu(actions);
        auto add=[&](QString label,NpcSchedule::Action op){
            return actions->addAction(t(label),&dialog,[&dialog,op]{dialog.done(10+op);});
        };
        add("Bind choice",NpcSchedule::Bind);
        add("New schedule",NpcSchedule::AddTable);
        add("Delete schedule",NpcSchedule::DeleteTable);
        actions->addSeparator();
        add("Add time entry",NpcSchedule::AddEntry);
        add("Delete time entry",NpcSchedule::DeleteEntry);
        actions->addSeparator();
        add("New path",NpcSchedule::AddPath);
        add("Delete path",NpcSchedule::DeletePath);
    }
    const auto result=dialog.exec();
    if (result>=10) {
        const auto op=NpcSchedule::Action(result-10);
        int s=table.currentIndex(),i=entry.currentIndex(),p=path.currentIndex();
        const int minute=(QTime(6,0).secsTo(time.time())/60+1440)%1440;
        QDialog confirm(this);
        confirm.setWindowTitle(gameNames.actor(name));
        QFormLayout changes(&confirm);
        QComboBox choice,binding,where,mode,face;
        QSpinBox x,y;
        QString summary=table.currentText()+"\n"+entry.currentText();
        if (op==NpcSchedule::Bind) {
            binding.addItem("null",-1);
            for (int n=0;n<npc.tables.size();++n) binding.addItem("#"+QString::number(n),n);
            for (int n=0;n<npc.choices.size();++n)
                choice.addItem(QString("#%1  →  %2").arg(n).arg(npc.choices[n]=="-"?"null":"#"+npc.choices[n]));
            changes.addRow("choices",&choice);
            changes.addRow(t("Schedules"),&binding);
            binding.setCurrentIndex(s+1);
            summary=t("Bind choice");
        } else if (op==NpcSchedule::AddPath) {
            where.addItems(npc.locations());
            where.setCurrentText(npcMap);
            for (auto b:{&x,&y}) b->setRange(-32768,32767);
            mode.addItems({"timed","speed"});
            face.addItems({"FACING_DOWN","FACING_UP","FACING_LEFT","FACING_RIGHT"});
            changes.addRow(t("Map"),&where);
            changes.addRow("X",&x);
            changes.addRow("Y",&y);
            changes.addRow(t("Movement"),&mode);
            changes.addRow("facing",&face);
            summary=t("New path")+" #"+QString::number(npc.paths.size());
        } else if (op==NpcSchedule::DeletePath) {
            if (!npc.paths.at(p).route.references.isEmpty()) {
                showError(t("Used by schedules")+" · "+npc.paths.at(p).route.references.join(", "));
                return;
            }
            summary=t("Delete path")+" · "+path.currentText();
        } else if (op==NpcSchedule::DeleteTable) {
            if (npc.choices.contains(QString::number(s))) { showError(t("Bind choice")+" · "+table.currentText()); return; }
            summary=t("Delete schedule")+" · "+table.currentText();
        } else if (op==NpcSchedule::AddEntry || op==NpcSchedule::AddTable) {
            summary=op==NpcSchedule::AddEntry?t("Add time entry")+" · "+table.currentText():
                t("New schedule")+" #"+QString::number(npc.tables.size())+"\n"+t("Unbound schedules do not trigger");
            summary+="\n"+time.time().toString("HH:mm")+" → "+path.currentText();
        } else summary=t("Delete time entry")+"\n"+summary;
        changes.addRow(new QLabel(summary));
        QDialogButtonBox accept(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
        changes.addRow(&accept);
        connect(&accept,&QDialogButtonBox::accepted,&confirm,&QDialog::accept);
        connect(&accept,&QDialogButtonBox::rejected,&confirm,&QDialog::reject);
        if (confirm.exec()) try {
            if (op==NpcSchedule::Bind) { s=binding.currentData().toInt(); i=choice.currentIndex(); }
            npc.modify(op,s,i,p,minute,where.currentText(),{x.value(),y.value()},mode.currentIndex()==1,face.currentIndex());
            rescan();
        } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
        return;
    }
    if (result==2) {
        const auto token=npc.paths.at(path.currentIndex()).map;
        const auto layout=token==npcMap?project.map.name:project.layoutForMap(token,fieldSeason()==3);
        if (token!="MAP_NONE" && !layout.isEmpty() && (layout==project.map.name || navigate(layout))) {
            const auto &record=npc.paths.at(path.currentIndex());
            if (record.route.references.isEmpty()) {
                QTreeWidgetItem standalone({gameNames.actor(name)+" #"+QString::number(path.currentIndex())});
                standalone.setData(0,Qt::UserRole,QVariant::fromValue(record.route.path()));
                standalone.setData(0,Qt::UserRole+4,name);
                standalone.setData(0,Qt::UserRole+5,record.facing);
                standalone.setData(0,Qt::UserRole+6,path.currentIndex());
                standalone.setData(0,Qt::UserRole+8,QVariant::fromValue(record.route));
                pages->setTabEnabled(1,true);
                openRouteItem(&standalone);
                return;
            }
            for (int i=0;i<routes->topLevelItemCount();++i) {
                auto target=routes->topLevelItem(i);
                if (target->data(0,Qt::UserRole+4).toString()!=name ||
                    target->data(0,Qt::UserRole+6).toInt()!=path.currentIndex() ||
                    target->data(0,Qt::UserRole+1).toInt()!=npc.tables[table.currentIndex()][entry.currentIndex()].minute) continue;
                target->setHidden(false);
                routes->setCurrentItem(target);
                editRoute();
                if (auto nodes=routePage->findChild<QListWidget*>("routePoints")) nodes->setCurrentRow(points.currentRow());
                return;
            }
        }
        status->setText(t("Off map")+" · "+token);
    } else if (result==QDialog::Accepted) try {
        const int minute=(QTime(6,0).secsTo(time.time())/60+1440)%1440;
        npc.change(table.currentIndex(),entry.currentIndex(),minute,path.currentIndex());
        rescan();
    } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
}

void Editor::editRoute()
{
    auto item=routes->currentItem();
    if (!item || item->isHidden()) { pages->setCurrentIndex(0); return; }
    openRouteItem(item);
}

void Editor::openRouteItem(QTreeWidgetItem *item)
{
    if (auto existing=routePage->findChild<QWidget*>("routeEditorPage")) {
        if (existing->property("title").toString()==item->text(0)) { pages->setCurrentIndex(1); return; }
        if (!closeRoute()) return;
    }
    const auto name=item->data(0,Qt::UserRole+4).toString();
    const auto title=item->text(0);
    const int index=item->data(0,Qt::UserRole+6).toInt();
    const auto path=item->data(0,Qt::UserRole).value<QPolygon>();
    auto state=std::make_shared<RouteSession>();
    state->route=item->data(0,Qt::UserRole+8).value<ScheduleRoute>();
    const auto file=project.root+(state->route.json()?"/data/npcs/"+name+
        (project.schedules.value(name).merged?"/schedule.json":"/paths.json"):"/src/npc_schedule_"+name+".cc");
    if (state->route.json()?!state->route.current():QFileInfo(file).canonicalFilePath()!=file ||
        !state->route.load(file,index,item->data(0,Qt::UserRole+7).toByteArray(),path)) {
        pages->setCurrentIndex(0);
        showError(t("Route changed or unsupported"));
        return;
    }

    const int departure=item->data(0,Qt::UserRole+1).toInt();
    auto gameTime=[=](int row){
        return QTime(6,0).addSecs(60*(departure+(row?state->route.parameter(row):0))).toString("HH:mm");
    };
    auto panelRoot=new QWidget;
    panelRoot->setObjectName("routeEditorPage");
    panelRoot->setProperty("title",title);
    routePage->layout()->addWidget(panelRoot);
    pages->tabBar()->show();
    pages->setTabEnabled(1,true);
    pages->setCurrentIndex(1);
    auto layout=new QVBoxLayout(panelRoot);
    auto heading=new QLabel(title+"   ·   "+npcMap);
    layout->addWidget(heading);
    auto top=new QHBoxLayout;
    layout->addLayout(top);
    auto player=new RoutePlayer(t,"playRoute");
    player->setObjectName("routePlayer");
    auto undo=new QPushButton(t("Undo"));
    auto redo=new QPushButton(t("Redo"));
    undo->setObjectName("routeUndo");
    redo->setObjectName("routeRedo");
    undo->setShortcut(QKeySequence::Undo);
    redo->setShortcut(QKeySequence::Redo);
    auto draw=new QPushButton(t("Draw path"));
    auto move=new QPushButton(t("Move points"));
    draw->setObjectName("drawPath");
    move->setObjectName("movePoints");
    auto modes=new QButtonGroup(panelRoot);
    for (auto mode:{draw,move}) {
        mode->setCheckable(true);
        modes->addButton(mode);
        top->addWidget(mode);
    }
    draw->setEnabled(state->route.canResize());
    top->addWidget(undo);
    top->addWidget(redo);
    auto playback=new QLabel;
    playback->setObjectName("routeStatus");
    top->addWidget(playback,1);
    layout->addWidget(player);

    auto split=new QSplitter;
    layout->addWidget(split,1);
    auto map=new RouteView;
    map->setObjectName("routeMap");
    connect(draw,&QPushButton::toggled,map,[map](bool checked){
        map->drawMode=checked;
        map->viewport()->setCursor(checked?Qt::CrossCursor:Qt::OpenHandCursor);
    });
    (state->route.canResize()?draw:move)->setChecked(true);
    map->walking=actors.walking.value(name);
    map->idle=actors.frames.value(name);
    map->facing=item->data(0,Qt::UserRole+5).toInt();
    const auto image=(previewing?preview:project).render(palette->currentIndex());
    map->scene()->addPixmap(QPixmap::fromImage(image));
    map->setSceneRect(QRectF(image.rect().united(path.boundingRect()).adjusted(-32,-32,32,32)));
    split->addWidget(map);
    auto panel=new QWidget;
    auto side=new QVBoxLayout(panel);
    side->setContentsMargins(6,0,0,0);
    auto nodes=new QListWidget;
    nodes->setObjectName("routePoints");
    auto actions=new QHBoxLayout;
    auto addX=new QPushButton(t("Add X"));
    auto addY=new QPushButton(t("Add Y"));
    auto remove=new QPushButton(t("Delete point"));
    addX->setObjectName("addX");
    addY->setObjectName("addY");
    remove->setObjectName("deletePoint");
    for (auto action:{addX,addY,remove}) actions->addWidget(action);
    side->addLayout(actions);
    auto hint=new QLabel(t(state->route.canResize()?"Draw help":"Missing matching header"));
    hint->setWordWrap(true);
    side->addWidget(hint);
    side->addWidget(nodes,1);
    auto controls=new QHBoxLayout;
    auto horizontal=new QSpinBox;
    auto vertical=new QSpinBox;
    horizontal->setObjectName("routeX");
    vertical->setObjectName("routeY");
    for (auto field:{horizontal,vertical}) {
        field->setRange(-32768,32767);
        field->setPrefix(field==horizontal?"X  ":"Y  ");
        field->setKeyboardTracking(false);
        controls->addWidget(field);
    }
    auto parameter=new QSpinBox;
    parameter->setObjectName("routeParameter");
    parameter->setRange(0,65535);
    parameter->setKeyboardTracking(false);
    parameter->setPrefix(t(state->route.speed?"Speed":"Minutes")+" ");
    controls->addWidget(parameter);
    side->addLayout(controls);
    auto delay=new QSpinBox;
    delay->setObjectName("routeDelay");
    delay->setRange(0,65535);
    delay->setKeyboardTracking(false);
    delay->setPrefix(t("Wait frames")+"  ");
    auto facing=new QComboBox;
    facing->addItems({t("Face down"),t("Face up"),t("Face left"),t("Face right")});
    auto waits=new QHBoxLayout;
    waits->addWidget(delay);
    waits->addWidget(facing);
    side->addLayout(waits);
    delay->setVisible(state->route.speed);
    facing->setVisible(state->route.speed);
    side->addWidget(new QLabel(QFileInfo(file).fileName()+" · "+t("Live source preview")));
    auto code=new QPlainTextEdit;
    code->setObjectName("routeCode");
    code->setReadOnly(true);
    code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    side->addWidget(code,2);
    auto usage=new QLabel(t("Used by schedules")+": "+state->route.references.join(", "));
    usage->setWordWrap(true);
    side->addWidget(usage);
    split->addWidget(panel);
    split->setSizes({660,400});
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
    auto save=buttons->button(QDialogButtonBox::Save);
    save->setObjectName("saveRoute");
    save->setShortcut(QKeySequence::Save);
    layout->addWidget(buttons);
    state->history.append({state->route,0});
    auto markSource=[=](int index){
        int line=0;
        auto text=state->route.preview(departure,index,line);
        if (code->toPlainText()!=text) code->setPlainText(text);
        auto cursor=QTextCursor(code->document()->findBlockByNumber(line));
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::EndOfBlock,QTextCursor::KeepAnchor);
        code->setTextCursor(cursor);
        code->ensureCursorVisible();
    };
    auto refresh=[=]{
        map->path=state->route.path();
        player->setDuration(state->route.duration());
        if (player->reset) player->reset();
        const int node=map->selected;
        QSignalBlocker guardDelay(delay),guardFacing(facing);
        delay->setEnabled(node>0);
        facing->setEnabled(node>0);
        delay->setValue(state->route.waitFrames(node));
        facing->setCurrentIndex(state->route.waitFacing(node));
        map->labels.clear();
        for (int row=0;row<map->path.size();++row) {
            int wait=state->route.waitFrames(row);
            map->labels.append(wait?t("Wait %1 f").arg(wait):
                !state->route.speed?gameTime(row):QString());
        }
        const QSignalBlocker guardNodes(nodes),guardParameter(parameter);
        addX->setEnabled(state->route.canResize() && map->path.size()<256);
        addY->setEnabled(addX->isEnabled());
        remove->setEnabled(state->route.canRemove(node));
        parameter->setEnabled(node>0);
        parameter->setValue(node?state->route.parameter(node):0);
        while (nodes->count()<map->path.size()) nodes->addItem(QString());
        while (nodes->count()>map->path.size()) delete nodes->takeItem(nodes->count()-1);
        nodes->setCurrentRow(node);
        for (int row=0;row<map->path.size();++row) {
            const auto coord=map->path[row];
            QString timing;
            if (!row || !state->route.speed) timing=gameTime(row);
            if (row) timing+="  "+(state->route.speed?QString("v=%1"):t("+%1 game min")).arg(state->route.parameter(row));
            if (state->route.waitFrames(row)) timing+="  "+t("Wait %1 f").arg(state->route.waitFrames(row));
            nodes->item(row)->setText(QString("%1   (%2, %3)   %4").arg(row).arg(coord.x()).arg(coord.y()).arg(state->route.detail(row)+"   "+timing));
        }
        QSignalBlocker guardX(horizontal),guardY(vertical);
        horizontal->setEnabled(state->route.controls(node,false));
        vertical->setEnabled(state->route.controls(node,true));
        horizontal->setValue(map->path[node].x());
        vertical->setValue(map->path[node].y());
        markSource(node);
        pages->setTabText(1,t("Edit route")+(state->route.changed()?" *":""));
        map->viewport()->update();
        save->setEnabled(state->route.changed());
        undo->setEnabled(state->position>0);
        redo->setEnabled(state->position+1<state->history.size());
    };
    map->commit=[=]{
        if (state->history[state->position].data.revised()==state->route.revised()) return;
        state->history.resize(++state->position);
        state->history.append({state->route,map->selected});
        refresh();
    };
    map->change=[=](QPoint coord){
        state->route.move(map->selected,coord);
        refresh();
    };
    map->select=[=](int node){
        QSignalBlocker block(nodes);
        nodes->setCurrentRow(node);
        state->history[state->position].node=node;
        map->selected=node;
        refresh();
    };
    connect(nodes,&QListWidget::currentRowChanged,panelRoot,[=](int row){
        if (row<0) return;
        map->select(row);
        map->centerOn(map->path[row]);
    });
    for (auto field:{horizontal,vertical})
        connect(field,&QSpinBox::valueChanged,panelRoot,[=]{
            map->change({horizontal->value(),vertical->value()});
            map->commit();
            map->setSceneRect(map->sceneRect().united(QRectF(map->path.boundingRect()).adjusted(-32,-32,32,32)));
            map->centerOn(map->path[map->selected]);
        });
    auto restore=[=]{
        state->route=state->history[state->position].data;
        map->selected=state->history[state->position].node;
        refresh();
        map->ensureVisible(QRectF(map->path[map->selected],QSizeF(1,1)));
    };
    connect(undo,&QPushButton::clicked,panelRoot,[=]{--state->position;restore();});
    connect(redo,&QPushButton::clicked,panelRoot,[=]{++state->position;restore();});
    connect(parameter,&QSpinBox::valueChanged,panelRoot,[=](int value){
        if (!map->selected) return;
        state->route.setParameter(map->selected,value);
        map->commit();
        refresh();
    });
    map->insert=[=](QPoint coord){
        if (!state->route.insert(map->selected,coord)) return;
        ++map->selected;
        map->commit();
        map->setSceneRect(map->sceneRect().united(QRectF(map->path.boundingRect()).adjusted(-32,-32,32,32)));
    };
    connect(addX,&QPushButton::clicked,panelRoot,[=]{
        auto point=map->path[map->selected];
        map->insert(point+QPoint(point.x()+16<image.width()?16:-16,0));
    });
    connect(addY,&QPushButton::clicked,panelRoot,[=]{
        auto point=map->path[map->selected];
        map->insert(point+QPoint(0,point.y()+16<image.height()?16:-16));
    });
    connect(remove,&QPushButton::clicked,panelRoot,[=]{
        if (!state->route.remove(map->selected)) return;
        --map->selected;
        map->commit();
    });

    auto updateWait=[=]{
        state->route.setWait(map->selected,delay->value(),facing->currentIndex());
        map->commit();
    };
    connect(delay,&QSpinBox::valueChanged,panelRoot,updateWait);
    connect(facing,&QComboBox::currentIndexChanged,panelRoot,updateWait);
    map->applyStroke=[=](const QPolygon &line){
        if (line.size()<2 || line.first()!=map->path.value(map->selected)) return;
        auto next=state->route;
        int cursor=map->selected;
        for (int index=1;index<line.size();++index) {
            if (!next.insert(cursor,line[index])) {
                playback->setText(t("Cannot insert stroke"));
                return;
            }
            ++cursor;
        }
        state->route=std::move(next);
        map->selected=cursor;
        map->commit();
        nodes->scrollToItem(nodes->currentItem());
        map->setSceneRect(map->sceneRect().united(QRectF(map->path.boundingRect()).adjusted(-32,-32,32,32)));
    };
    map->contextMenu=[=](int hit,QPoint point){
        player->stop();
        QMenu menu(map);
        menu.setObjectName("routeMenu");
        if (hit>=0) {
            map->select(hit);
            auto extend=menu.addAction(t("Draw from here"));
            extend->setEnabled(draw->isEnabled());
            connect(extend,&QAction::triggered,draw,&QPushButton::click);
            if (hit && state->route.speed) {
                auto wait=menu.addAction(t("Wait frames"));
                connect(wait,&QAction::triggered,panelRoot,[=]{delay->setFocus();delay->selectAll();});
            }
            auto erase=menu.addAction(t("Delete point"));
            erase->setObjectName("deleteHere");
            erase->setEnabled(state->route.canRemove(hit));
            connect(erase,&QAction::triggered,remove,&QPushButton::click);
        } else {
            int segment=-1;
            QPoint target=point;
            double best=8/map->transform().m11();
            for (int node=1;node<map->path.size();++node) {
                const auto first=map->path[node-1],last=map->path[node];
                const QPoint projected(qBound(qMin(first.x(),last.x()),point.x(),qMax(first.x(),last.x())),
                                       qBound(qMin(first.y(),last.y()),point.y(),qMax(first.y(),last.y())));
                const double distance=QLineF(point,projected).length();
                if (distance>best || projected==first || projected==last) continue;
                best=distance;
                segment=node-1;
                target=projected;
            }
            auto add=menu.addAction(t(segment>=0?"Split segment":"Connect here"));
            add->setObjectName("insertHere");
            add->setEnabled(addX->isEnabled());
            connect(add,&QAction::triggered,panelRoot,[=]{
                if (segment>=0) map->select(segment);
                const auto from=map->path[map->selected];
                QPolygon line;
                line << from;
                if (from.x()!=target.x() && from.y()!=target.y())
                    line<<QPoint(target.x(),from.y());
                line<<target;
                map->applyStroke(line);
            });
        }
        menu.exec(map->viewport()->mapToGlobal(map->mapFromScene(point)));
    };
    player->draw=[=](qint64 current){
        map->playing=true;
        const auto sample=state->route.frameAt(current);
        if (sample.node) {
            const auto node=sample.node,left=sample.left;
            const bool waiting=sample.waiting;
            if (map->property("currentNode").toInt()!=node) {
                map->setProperty("currentNode",node);
                markSource(node);
            }
            for (int row=0;row<nodes->count();++row)
                nodes->item(row)->setBackground(row==node?QBrush(waiting?QColor("#ffe2bb"):QColor("#cef3ea")):QBrush());
            const auto seconds=QString::number(left/60.0/player->speed(),'f',1);
            map->countdown=waiting?t("Wait %1 f").arg(left):QString();
            map->marker=sample.position;
            map->facing=sample.facing;
            playback->setText(waiting?t("Waiting at %1 · %2 f · %3 s").arg(node).arg(left).arg(seconds):
                               t("To %1 · %2 s").arg(node).arg(seconds));
            map->phase=current/7;
            map->setProperty("walkFacing",map->facing);
            map->setProperty("waiting",waiting);
            map->ensureVisible(QRectF(map->marker-QPointF(16,46),QSizeF(32,62)));
            map->viewport()->update();
            return;
        }
    };
    player->reset=[=]{
        map->playing=false;
        map->setProperty("currentNode",0);
        map->countdown.clear();
        for (int row=0;row<nodes->count();++row) nodes->item(row)->setBackground(QBrush());
        map->setProperty("waiting",false);
        playback->setText(t("Preview walk"));
        map->viewport()->update();
    };
    connect(player->findChild<QPushButton*>("stopPlayback"),&QPushButton::clicked,panelRoot,[=]{
        markSource(map->selected);
        map->centerOn(map->path.first());
    });
    connect(buttons,&QDialogButtonBox::rejected,panelRoot,[this]{closeRoute();});
    connect(buttons,&QDialogButtonBox::accepted,panelRoot,[=]{
        if (QMessageBox::question(panelRoot,t("Save"),t("Save changes to %1?").arg(QFileInfo(file).fileName()+
            (state->route.resized() && !state->route.json()?" + "+state->route.headerName():QString()))+
            "\n"+usage->text()+"\n"+t("Shared route warning"),QMessageBox::Save|QMessageBox::Cancel,
            QMessageBox::Cancel)!=QMessageBox::Save) return;
        if (!state->route.save()) {
            QMessageBox::critical(panelRoot,t("Project error"),t("Route save failed"));
            return;
        }
        closeRoute(true);
        if (state->route.json()) { rescan(); return; }
        loadRoutes();
        const auto matches=routes->findItems(title,Qt::MatchExactly);
        if (!matches.isEmpty()) routes->setCurrentItem(matches.first());
        updateMaps();
        status->setText(t("Saved and verified"));
    });
    map->select(state->route.canResize()?path.size()-1:0);
    QTimer::singleShot(0,panelRoot,[map]{map->centerOn(map->path.boundingRect().center());});
}
