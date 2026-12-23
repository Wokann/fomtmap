#include "editor.h"
#include "mapextras.h"
#include <QtWidgets>

namespace {
class Picture : public QLabel {
public:
    int scale=1;
    std::function<void(QPoint)> pick;
    void showImage(QImage image) {
        setPixmap(QPixmap::fromImage(image.scaled(image.size()*scale)));
        setFixedSize(image.size()*scale);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (pick) pick({e->pos().x()/scale,e->pos().y()/scale});
    }
};
struct Inspector : QDialog {
    Picture picture;
    QFormLayout *form;
    QScrollArea scroll;
    explicit Inspector(QWidget *parent,QString title):QDialog(parent) {
        setWindowTitle(title);
        auto box=new QHBoxLayout(this);
        scroll.setWidget(&picture);
        scroll.setAlignment(Qt::AlignCenter);
        box->addWidget(&scroll,1);
        form=new QFormLayout;
        box->addLayout(form);
        resize(1060,630);
    }
    ~Inspector() override { scroll.takeWidget(); }
};
QPoint point(QJsonValue v) { return {v[0].toInt(),v[1].toInt()}; }
void dot(QImage &image,QPoint pos,bool active)
{
    QPainter p(&image);
    p.setBrush(active?QColor("#ff5040"):QColor("#40cdea"));
    p.setPen(Qt::black);
    p.drawEllipse(pos,3,3);
}
}

void Editor::mapTools(QMenu *menu)
{
    auto add=[&](QString label,QString file,std::function<void()> fn){
        auto action=menu->addAction(t(label));
        action->setEnabled(!project.root.isEmpty() && QFileInfo::exists(project.root+"/"+file));
        connect(action,&QAction::triggered,this,[this,fn]{
            try { fn(); } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
        });
    };
    add("Town map","data/maps/town_map.json",[this]{editMini(false);});
    add("Farm map","data/maps/farm/farm_map.json",[this]{editMini(true);});
    auto token=project.locationForLayout(project.map.name);
    if (project.map.name=="tutorial_crop_field" || project.map.name=="tutorial_pasture") token="MAP_FARM";
    auto dir=QFileInfo(project.mapSources.locationPaths.value(token)).path()+"/";
    add("Relocation points",dir+"relocation.json",[=]{editRelocation(dir+"relocation.json");});
    add("Tile animation",dir+"animations.json",[=]{editAnimation(dir+"animations.json");});
    menu->addSeparator();
}

void Editor::editRelocation(QString file)
{
    MapExtras data(project,file);
    const auto values=data.doc.value("MAP_DATA_"+project.map.name.toUpper()).toObject();
    QVector<QPoint> points;
    for (int i=0;i<values.size();++i) {
        auto v=values.value(QString::number(i));
        if (v.toArray().size()!=2) throw std::runtime_error(file.toStdString());
        points.append(point(v));
    }
    if (points.isEmpty()) throw std::runtime_error(file.toStdString());
    Inspector d(this,t("Relocation points"));
    d.picture.scale=2;
    auto form=d.form;
    QComboBox list;
    QSpinBox x,y;
    x.setRange(0,project.map.width*8-1);
    y.setRange(0,project.map.height*8-1);
    QPushButton add("+"),remove(t("Delete point")),save(t("Save"));
    form->addRow(new QLabel(t("Random fallback on collision only")));
    form->addRow(project.map.name,&list);
    form->addRow("X",&x);
    form->addRow("Y",&y);
    form->addRow(&add,&remove);
    form->addRow(&save);
    const auto base=project.render(palette->currentIndex());
    auto draw=[&]{
        auto image=base;
        for (int i=0;i<points.size();++i) dot(image,points[i],i==list.currentIndex());
        d.picture.showImage(image);
        remove.setEnabled(points.size()>1);
    };
    auto select=[&](int id){
        QSignalBlocker a(x),b(y),c(list);
        list.clear();
        for (int i=0;i<points.size();++i) list.addItem("#"+QString::number(i));
        list.setCurrentIndex(id);
        x.setValue(points[id].x());
        y.setValue(points[id].y());
        draw();
    };
    auto move=[&]{points[list.currentIndex()]={x.value(),y.value()};draw();};
    connect(&x,&QSpinBox::valueChanged,&d,move);
    connect(&y,&QSpinBox::valueChanged,&d,move);
    connect(&list,&QComboBox::currentIndexChanged,&d,select);
    d.picture.pick=[&](QPoint p){x.setValue(p.x());y.setValue(p.y());};
    connect(&add,&QPushButton::clicked,&d,[&]{points.append(QPoint(x.value(),y.value()));select(points.size()-1);});
    connect(&remove,&QPushButton::clicked,&d,[&]{points.removeAt(list.currentIndex());select(0);});
    connect(&save,&QPushButton::clicked,&d,&QDialog::accept);
    select(0);
    if (d.exec()) data.relocate(project.map,points);
}

void Editor::editAnimation(QString file)
{
    MapExtras data(project,file);
    Inspector d(this,t("Tile animation"));
    Project preview=project;
    for (int i=0;i<scenes.patches.size();++i)
        if (scenes.patches[i].symbol=="gRoseSquareHarvestFestivalVisual") scenes.apply(preview,{i});
    auto form=d.form;
    QComboBox list;
    for (auto key:data.doc.keys())
        if (key.contains("Winter")==project.map.name.endsWith("_winter")) list.addItem(key);
    if (!list.count()) throw std::runtime_error(file.toStdString());
    QSpinBox start,duration;
    QSlider frame(Qt::Horizontal);
    QTimer timer;
    QCheckBox play(t("Play"));
    QPushButton save(t("Save"));
    duration.setRange(1,255);
    form->addRow(&list);
    form->addRow("destinationTile",&start);
    form->addRow("frameDuration",&duration);
    form->addRow(&play,&frame);
    form->addRow(new QLabel(t("Manual preview. Native triggers are not evaluated.")));
    form->addRow(&save);
    std::unique_ptr<FrameStream> stream;
    auto draw=[&]{if (stream) d.picture.showImage(stream->preview(preview,start.value(),frame.value(),palette->currentIndex()));};
    auto speed=[&]{timer.setInterval(qRound(duration.value()*1000./60));};
    auto select=[&]{
        timer.stop();
        stream.reset();
        try {
            auto v=data.doc.value(list.currentText());
            FrameStream next(project,v["frames"].toString());
            start.setRange(0,1024-next.tiles);
            start.setValue(v["destinationTile"].toInt());
            duration.setValue(v["frameDuration"].toInt());
            frame.setRange(0,next.frames.size()-1);
            frame.setValue(0);
            stream=std::make_unique<FrameStream>(std::move(next));
            speed(); draw();
            save.setEnabled(true);
            if (play.isChecked()) timer.start();
        } catch (const std::exception &e) {stream.reset();save.setEnabled(false);d.picture.setText(QString::fromUtf8(e.what()));}
    };
    connect(&list,&QComboBox::currentIndexChanged,&d,select);
    connect(&frame,&QSlider::valueChanged,&d,draw);
    connect(&duration,&QSpinBox::valueChanged,&d,speed);
    connect(&start,&QSpinBox::valueChanged,&d,draw);
    connect(&timer,&QTimer::timeout,&d,[&]{frame.setValue((frame.value()+1)%(frame.maximum()+1));});
    connect(&play,&QCheckBox::toggled,&d,[&](bool on){if (on) timer.start();else timer.stop();});
    connect(&save,&QPushButton::clicked,&d,&QDialog::accept);
    select();
    if (d.exec()) data.animation(list.currentText(),start.value(),duration.value());
}

void Editor::editMini(bool farm)
{
    MapExtras data(project,farm?"data/maps/farm/farm_map.json":"data/maps/town_map.json");
    Inspector d(this,t(farm?"Farm map":"Town map"));
    if (!farm) d.resize(1170,610);
    d.picture.scale=farm?1:3;
    auto form=d.form;
    QTabWidget mode;
    QComboBox season,layer,field;
    for (int i=0;i<4;++i) season.addItem(gameNames.season(i,t));
    season.setCurrentIndex(fieldSeason());
    form->addRow(&season);
    QMap<QString,QComboBox*> choices;
    const auto buildings=data.doc.value("buildings").toObject();
    const QStringList groups=farm?buildings.keys():QStringList{"MountainCottage","TownCottage","SeasideCottage"};
    for (auto key:groups) {
        auto box=new QComboBox;
        box->addItems(farm?buildings.value(key).toObject().keys():QStringList{"−","+"});
        choices.insert(key,box);
        form->addRow(key,box);
    }
    auto add=[&](QStringList path){field.addItem(path.join(" · "),path);};
    if (farm) {
        for (auto key:data.doc.value("indoorMarkerOrigins").toObject().keys()) add({"indoorMarkerOrigins",key});
        for (auto key:groups) for (auto id:buildings.value(key).toObject().keys()) add({"buildings",key,id,"originTiles"});
    } else {
        for (QString group:{"hotspots","markers"}) {
            auto entries=data.doc.value(group).toObject();
            auto ids=entries.keys();
            if (group=="hotspots") std::sort(ids.begin(),ids.end(),[](QString a,QString b){return a.toInt()<b.toInt();});
            for (auto id:ids) {
                if (group=="hotspots") {
                    add({group,id,"cursorBounds"});
                    add({group,id,"destinationPixels"});
                } else {
                    if (entries.value(id)["positionPixels"].isArray()) add({group,id,"positionPixels"});
                    for (auto n:entries.value(id)["regions"].toObject().keys()) {
                        add({group,id,"regions",n,"positionPixels"});
                        add({group,id,"regions",n,"boundsPixels"});
                    }
                }
            }
        }
    }
    form->addRow(&mode);
    auto coords=new QWidget;
    auto tiles=new QWidget;
    mode.addTab(coords,t("Map coordinates"));
    mode.addTab(tiles,t("Tile layers"));
    QFormLayout c(coords),l(tiles);
    QSpinBox values[4],x,y,id,bankIndex;
    QLabel info;
    info.setWordWrap(true);
    c.addRow(&field);
    c.addRow(&info);
    for (int i=0;i<4;++i) c.addRow(QStringList{"X","Y","X2","Y2"}[i],&values[i]);
    QCheckBox h(t("Flip H")),v(t("Flip V"));
    l.addRow(&layer);
    l.addRow("X",&x);l.addRow("Y",&y);
    l.addRow("ID",&id);l.addRow("PAL",&bankIndex);
    l.addRow(&h,&v);
    QPushButton save(t("Save"));
    form->addRow(&save);
    field.setMaximumWidth(355);
    std::unique_ptr<MiniMap> map;
    auto keys=[&]{return field.currentData().toStringList();};
    auto draw=[&]{
        if (!map) return;
        auto image=map->render();
        QPoint pos(values[0].value(),values[1].value());
        auto path=keys();
        if (mode.currentIndex()==1) {
            QPainter p(&image);
            p.setPen(Qt::red);
            p.drawRect(8*x.value(),8*y.value(),7,7);
        } else if (path.last()=="cursorBounds") {
            QPainter p(&image);
            p.setPen(Qt::red);
            p.drawRect(QRect(pos,QPoint(values[2].value(),values[3].value())));
        } else if (path.last()=="originTiles") dot(image,pos*8,true);
        else if (path.last()!="destinationPixels" && path.last()!="boundsPixels") dot(image,pos,true);
        d.picture.showImage(image);
    };
    auto selectField=[&]{
        const auto path=keys();
        if (path.isEmpty()) return;
        QJsonValue parent=data.doc;
        for (int i=0;i<path.size()-1;++i) parent=parent[path[i]];
        const auto a=parent[path.last()].toArray();
        bool world=path.last()=="destinationPixels" || path.last()=="boundsPixels";
        info.setText(parent["map"].toString()+" "+parent["primaryText"].toString()+
                     (world?"\n"+t("World pixels"):""));
        for (int i=0;i<4;++i) {
            QSignalBlocker block(values[i]);
            values[i].setEnabled(i<a.size());
            values[i].setVisible(i<a.size());
            c.labelForField(&values[i])->setVisible(i<a.size());
            int max=world?65535:farm?(i%2?351:511):(i%2?103:239);
            if (path.last()=="originTiles") max=(i%2?44:64)-parent["sizeTiles"][i%2].toInt();
            values[i].setRange(0,max);
            values[i].setValue(i<a.size()?a.at(i).toInt():0);
        }
        draw();
    };
    auto selectCell=[&]{
        if (!map || layer.currentIndex()<0) return;
        auto value=map->layers[layer.currentIndex()].cell({x.value(),y.value()});
        id.setValue(value&1023);
        bankIndex.setValue(value>>12);
        h.setChecked(value&1024);
        v.setChecked(value&2048);
        draw();
    };
    auto selectLayer=[&]{
        if (!map || layer.currentIndex()<0) return;
        auto rect=map->layers[layer.currentIndex()].rect;
        QSignalBlocker a(x),b(y);
        x.setRange(rect.left(),rect.right());
        y.setRange(rect.top(),rect.bottom());
        id.setRange(0,1023);
        bankIndex.setRange(0,15);
        selectCell();
    };
    auto load=[&]{
        QMap<QString,int> options;
        for (auto key:groups) options.insert(key,choices[key]->currentIndex());
        try {
            map=std::make_unique<MiniMap>(project,farm,season.currentIndex(),options);
            QSignalBlocker block(layer);
            int old=layer.currentIndex();
            layer.clear();
            for (auto &item:map->layers) layer.addItem(item.symbol);
            if (old>=0 && old<layer.count()) layer.setCurrentIndex(old);
            selectLayer();
            save.setEnabled(true);
        } catch (const std::exception &e) {
            map.reset();
            save.setEnabled(false);
            d.picture.setText(QString::fromUtf8(e.what()));
            d.picture.setFixedSize(d.picture.sizeHint());
        }
    };
    d.picture.pick=[&](QPoint pos){
        if (!map) return;
        if (mode.currentIndex()==1) {
            QPoint tile(pos.x()/8,pos.y()/8);
            if (!map->layers.at(layer.currentIndex()).rect.contains(tile)) return;
            x.setValue(tile.x());y.setValue(tile.y());
        } else {
            auto key=keys().last();
            if (key=="destinationPixels" || key=="boundsPixels") return;
            int unit=key=="originTiles"?8:1;
            values[0].setValue(pos.x()/unit);values[1].setValue(pos.y()/unit);
        }
    };
    for (auto box:choices) connect(box,&QComboBox::currentIndexChanged,&d,load);
    connect(&season,&QComboBox::currentIndexChanged,&d,load);
    connect(&field,&QComboBox::currentIndexChanged,&d,selectField);
    connect(&layer,&QComboBox::currentIndexChanged,&d,selectLayer);
    connect(&mode,&QTabWidget::currentChanged,&d,draw);
    for (auto &box:values) connect(&box,&QSpinBox::valueChanged,&d,draw);
    for (auto box:{&x,&y}) connect(box,&QSpinBox::valueChanged,&d,selectCell);
    connect(&save,&QPushButton::clicked,&d,[&]{
        if (!map) return;
        try {
            if (mode.currentIndex()==1) {
                int value=id.value()|(bankIndex.value()<<12)|(h.isChecked()?1024:0)|(v.isChecked()?2048:0);
                map->set(layer.currentIndex(),{x.value(),y.value()},value);
            } else {
                QJsonArray result;
                for (auto &box:values) if (box.isEnabled()) result.append(box.value());
                const int extra=keys().last()=="boundsPixels"?1:0;
                if (result.size()==4 && (result[0].toInt()+extra>result[2].toInt() || result[1].toInt()+extra>result[3].toInt()))
                    throw std::runtime_error("X/Y > X2/Y2");
                data.save(keys(),result);
            }
            d.accept();
        } catch (const std::exception &e) {showError(QString::fromUtf8(e.what()));}
    });
    selectField();
    load();
    d.exec();
}
