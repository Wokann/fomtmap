#include "preferences.h"
#include "editor.h"
#include "routeplayer.h"

#include <QtWidgets>

namespace {
constexpr auto recentKey="projects/recent";
constexpr auto rememberKey="projects/remember";

struct Panel { const char *name; QList<int> sizes; };
const QList<Panel> panels={{"scriptSplit",{400,400}}};

QAction *command(QMenu *menu,const QString &title,std::function<void()> run,bool enabled=true)
{
    auto action=menu->addAction(title);
    action->setEnabled(enabled);
    QObject::connect(action,&QAction::triggered,menu,std::move(run));
    return action;
}

void check(QMenu *menu,const QString &title,QAbstractButton *button)
{
    auto action=command(menu,title,[button]{button->click();},button->isEnabled());
    action->setCheckable(true);
    action->setChecked(button->isChecked());
    action->setObjectName("menu_"+button->objectName());
}

void options(QMenu *menu,const QString &title,QComboBox *combo)
{
    auto sub=menu->addMenu(title);
    sub->setObjectName("menu_"+combo->objectName());
    auto group=new QActionGroup(sub);
    for (int i=0;i<combo->count();++i) {
        auto action=command(sub,combo->itemText(i),[combo,i]{combo->setCurrentIndex(i);});
        group->addAction(action);
        action->setCheckable(true);
        action->setChecked(i==combo->currentIndex());
    }
}
}

void Editor::recordProject()
{
    auto settings=editorSettings();
    settings.setValue("region",project.region);
    if (!settings.value(rememberKey,true).toBool()) return;
    auto entries=settings.value(recentKey).toList();
#ifdef Q_OS_WIN
    const auto pathCase=Qt::CaseInsensitive;
#else
    const auto pathCase=Qt::CaseSensitive;
#endif
    for (int i=entries.size()-1;i>=0;--i)
        if (entries.at(i).toMap().value("path").toString().compare(project.root,pathCase)==0)
            entries.removeAt(i);
    entries.prepend(QVariantMap{{"path",project.root},{"region",project.region},{"localization",project.localization}});
    settings.setValue(recentKey,entries.mid(0,10));
}

void Editor::buildWorkspace()
{
    workspace=new QMainWindow;
    workspace->setObjectName("mapWorkspace");
    workspace->setDockOptions(QMainWindow::AllowNestedDocks|QMainWindow::AllowTabbedDocks|
                              QMainWindow::GroupedDragging);
    workspace->setCorner(Qt::BottomLeftCorner,Qt::LeftDockWidgetArea);
    workspace->setCorner(Qt::BottomRightCorner,Qt::RightDockWidgetArea);
    auto make=[this](QString id,QString title){
        auto dock=new QDockWidget(workspace);
        dock->setObjectName(id);
        bind(dock,title,"windowTitle");
        return dock;
    };
    catalogDock=make("catalogDock","Project catalog");
    tilesDock=make("tilesDock","Tiles and layers");
    eventsDock=make("eventsDock","Terrain & events");
    scriptDock=make("scriptDock","Scripts and text");
    auto toolbar=[this](QString id,QString title){
        auto bar=new QToolBar(workspace);
        bar->setObjectName(id);
        bind(bar,title,"windowTitle");
        workspace->addToolBar(bar);
        return bar;
    };
    drawBar=toolbar("drawBar","Drawing tools");
    overlayBar=toolbar("overlayBar","Overlay");
    displayBar=toolbar("displayBar","Display tools");
    catalogDock->setWidget(catalogPanel=browser());
    mapViews=new QStackedWidget;
    mapViews->addWidget(middle());
    workspace->setCentralWidget(mapViews);
    tilesDock->setWidget(inspector());
    bottomViews=new QStackedWidget;
    bottomViews->addWidget(sourcePanel);
    scriptDock->setWidget(bottomViews);
    workspace->addDockWidget(Qt::LeftDockWidgetArea,catalogDock);
    workspace->addDockWidget(Qt::RightDockWidgetArea,tilesDock);
    workspace->splitDockWidget(tilesDock,eventsDock,Qt::Vertical);
    workspace->addDockWidget(Qt::BottomDockWidgetArea,scriptDock);
    workViews=new QStackedWidget;
    workViews->addWidget(workspace);
    scriptView=new QSplitter;
    scriptView->setObjectName("expandedScriptView");
    scriptView->setChildrenCollapsible(false);
    auto body=new QWidget;
    auto layout=new QVBoxLayout(body);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(0);
    scriptView->addWidget(body);
    workViews->addWidget(scriptView);
    connect(new QShortcut(QKeySequence(Qt::Key_F11),this),&QShortcut::activated,this,&Editor::toggleFocus);
}

void Editor::setScriptExpanded(bool expanded)
{
    if (expanded==(workViews->currentWidget()==scriptView)) return;
    // Reuse the live widgets so cursor positions, undo history and event filters
    // survive the view switch. Leave the dock layout and floating geometry intact.
    if (expanded) {
        if (!focusLayout.isEmpty()) toggleFocus();
        suspendFloats(true);
        const int width=qBound(180,scriptView->property("catalogWidth").isValid()
            ? scriptView->property("catalogWidth").toInt() : qMax(300,catalogPanel->width()),workViews->width()/3);
        auto body=scriptView->widget(0)->layout();
        body->addWidget(scriptHeader);
        body->addWidget(sourcePanel);
        scriptView->insertWidget(0,catalogPanel);
        scriptView->setStretchFactor(1,1);
        scriptView->setSizes({width,workViews->width()-width});
        workViews->setCurrentWidget(scriptView);
    } else {
        scriptView->setProperty("catalogWidth",catalogPanel->width());
        catalogDock->setWidget(catalogPanel);
        scriptDock->setTitleBarWidget(scriptHeader);
        bottomViews->insertWidget(0,sourcePanel);
        bottomViews->setCurrentWidget(sourcePanel);
        workViews->setCurrentWidget(workspace);
        suspendFloats(false);
    }
    for (auto widget:{catalogPanel,scriptHeader,sourcePanel}) widget->show();
    bottomTabs->setEnabled(!expanded);
    expandScript->setChecked(expanded);
    source->setFocus();
}

void Editor::loadLayout()
{
    layoutLoaded=true;
    const auto state=editorSettings().value("ui/docks").toByteArray();
    if (state.isEmpty() || !workspace->restoreState(state,1)) {
        workspace->resizeDocks({catalogDock,tilesDock},{218,315},Qt::Horizontal);
        workspace->resizeDocks({tilesDock,eventsDock},{355,300},Qt::Vertical);
        workspace->resizeDocks({scriptDock},{220},Qt::Vertical);
    }
}

void Editor::resetLayout()
{
    setScriptExpanded(false);
    focusLayout.clear();
    for (auto dock:{catalogDock,tilesDock,eventsDock,scriptDock}) {
        dock->setFloating(false);
        workspace->removeDockWidget(dock);
    }
    workspace->addDockWidget(Qt::LeftDockWidgetArea,catalogDock);
    workspace->addDockWidget(Qt::RightDockWidgetArea,tilesDock);
    workspace->splitDockWidget(tilesDock,eventsDock,Qt::Vertical);
    workspace->addDockWidget(Qt::BottomDockWidgetArea,scriptDock);
    for (auto dock:{catalogDock,tilesDock,eventsDock,scriptDock}) dock->show();
    for (auto bar:{drawBar,overlayBar,displayBar}) {
        workspace->removeToolBar(bar);
        workspace->addToolBar(Qt::TopToolBarArea,bar);
        bar->show();
    }
    calendarRow->show();
    playbackRow->show();
    auto settings=editorSettings();
    settings.remove("ui/docks");
    for (const auto &panel:panels) {
        findChild<QSplitter*>(panel.name)->setSizes(panel.sizes);
        settings.remove("ui/"+QString(panel.name));
    }
    loadLayout();
}

void Editor::toggleFocus()
{
    if (!layoutLoaded || pages->currentIndex()!=0) return;
    setScriptExpanded(false);
    if (focusLayout.isEmpty()) {
        focusLayout=workspace->saveState(1);
        for (auto dock:{catalogDock,tilesDock,eventsDock,scriptDock}) dock->hide();
        for (auto bar:{drawBar,overlayBar,displayBar}) bar->hide();
        calendarRow->hide();
        playbackRow->hide();
        canvas->setFocus();
    } else {
        calendarRow->show();
        playbackRow->show();
        workspace->restoreState(focusLayout,1);
        focusLayout.clear();
    }
}

void Editor::revealScript()
{
    if (workViews->currentWidget()==scriptView) return;
    if (!focusLayout.isEmpty()) toggleFocus();
    scriptDock->show();
    scriptDock->raise();
}

void Editor::suspendFloats(bool suspend)
{
    for (auto panel:QList<QWidget*>{catalogDock,tilesDock,eventsDock,scriptDock,drawBar,overlayBar,displayBar}) {
        if (suspend && panel->isWindow() && !panel->isHidden()) {
            panel->setProperty("resumePanel",true);
            panel->hide();
        } else if (!suspend && panel->property("resumePanel").toBool()) {
            panel->setProperty("resumePanel",false);
            panel->show();
        }
    }
}

void Editor::setupPreferences()
{
    auto settings=editorSettings();
    const auto geometry=settings.value("ui/geometry").toByteArray();
    if (!geometry.isEmpty()) restoreGeometry(geometry);
    for (const auto &panel:panels) {
        auto split=findChild<QSplitter*>(panel.name);
        const QString key="ui/"+split->objectName();
        if (settings.contains(key)) split->restoreState(settings.value(key).toByteArray());
        connect(split,&QSplitter::splitterMoved,this,[split,key]{
            editorSettings().setValue(key,split->saveState());
        });
    }
    regionBox->setCurrentText(settings.value("region","jp").toString().toUpper());
    canvas->setScale(settings.value("ui/mapScale",2).toInt());
    atlas->setScale(settings.value("ui/atlasScale",2).toInt());
    mary->scaleBy(settings.value("ui/scriptZoom",0).toInt());
    regional->scaleBy(settings.value("ui/textZoom",0).toInt());
    for (auto name:{"grid","wrap","showNpcs","showRoutes","showItems"}) {
        auto box=findChild<QCheckBox*>(name);
        const auto key="ui/"+box->objectName();
        box->setChecked(settings.value(key,box->isChecked()).toBool());
        connect(box,&QCheckBox::toggled,this,[key](bool on){editorSettings().setValue(key,on);});
    }
    for (int i=0;i<3;++i) {
        const auto key="ui/"+visible[i]->objectName();
        preferredVisibility[i]=settings.value(key,true).toBool();
        connect(visible[i],&QCheckBox::toggled,this,[key](bool on){editorSettings().setValue(key,on);});
    }
    for (auto combo:{tileMode,palette,groupSpan}) {
        const auto key="ui/"+combo->objectName();
        const auto value=settings.value(key,combo->currentIndex()).toInt();
        if (value>=0 && value<combo->count()) combo->setCurrentIndex(value);
        connect(combo,&QComboBox::currentIndexChanged,this,[key](int i){editorSettings().setValue(key,i);});
    }
    preferredLayer=qBound(0,settings.value("ui/layer",0).toInt(),3);
    if (auto choice=overlay->button(settings.value("ui/overlay",0).toInt())) choice->setChecked(true);
    if (auto choice=itemOverlay->button(settings.value("ui/itemOverlay",0).toInt())) choice->setChecked(true);
    for (auto group:{overlay,itemOverlay,layer}) {
        const auto key="ui/"+group->objectName();
        connect(group,&QButtonGroup::idClicked,this,[key](int id){editorSettings().setValue(key,id);});
    }
}

void Editor::setupMenus()
{
    auto bar=menuBar();
    bar->setNativeMenuBar(false);
    auto menu=[this,bar](QString title,QString name,auto populate){
        auto m=bar->addMenu("");
        m->setObjectName(name);
        bind(m,title,"title");
        connect(m,&QMenu::aboutToShow,this,[m,populate]{
            // Submenus belong to the parent menu, not to their menu actions.
            qDeleteAll(m->findChildren<QMenu*>(QString(),Qt::FindDirectChildrenOnly));
            m->clear();
            populate(m);
        });
    };
    auto onMap=[this]{return !project.root.isEmpty() && pages->currentIndex()==0;};
    auto action=[this](QMenu *m,QString key,QString name,QString routeName=QString()){
        QPointer<QPushButton> button=pages->currentIndex()==1?routePage->findChild<QPushButton*>(routeName):
            findChild<QPushButton*>(name);
        const bool available=button && button->isEnabled() && (pages->currentIndex()==0 || !routeName.isEmpty());
        auto title=t(key);
        if (button && (pages->currentIndex()==0 || !routeName.isEmpty()) && !button->shortcut().isEmpty())
            title+="\t"+button->shortcut().toString(QKeySequence::NativeText);
        auto a=command(m,title,[button]{if (button) button->click();},available);
        a->setObjectName("menu_"+name);
    };
    menu("File","fileMenu",[=](QMenu *m){
        action(m,"Open project","open");
        auto recent=m->addMenu(t("Recent projects"));
        recent->setObjectName("recentProjects");
        recent->setEnabled(pages->currentIndex()==0);
        const auto entries=editorSettings().value(recentKey).toList();
        if (entries.isEmpty()) recent->addAction(t("No recent projects"))->setEnabled(false);
        for (const auto &entry:entries) {
            const auto path=entry.toMap().value("path").toString();
            const auto region=entry.toMap().value("region","jp").toString();
            auto label=QDir::toNativeSeparators(path).replace("&","&&")+"  ["+region.toUpper()+"]";
            const auto loc=entry.toMap().value("localization").toString();
            if (!loc.isEmpty()) label+="  "+loc;
            auto a=command(recent,label,[this,path,region,loc]{openProject(path,region,{},loc);});
            a->setData(path);
        }
        recent->addSeparator();
        command(recent,t("Clear recent projects"),[]{editorSettings().remove(recentKey);},!entries.isEmpty())
            ->setObjectName("clearRecent");
        m->addSeparator();
        action(m,"Save","save","saveRoute");
        action(m,"Rescan","reload");
        m->addSeparator();
        command(m,t("Exit"),[this]{close();});
    });
    menu("Edit menu","editMenu",[=](QMenu *m){
        action(m,"Undo","undo","routeUndo");
        action(m,"Redo","redo","routeRedo");
        m->addSeparator();
        command(m,t("Find"),[this]{revealScript(); emit source->findRequested();},onMap());
        action(m,"Open externally","external");
        action(m,"Back","back");
    });
    menu("View menu","viewMenu",[=](QMenu *m){
        check(m,t("Grid"),findChild<QCheckBox*>("grid"));
        check(m,t("Field items"),showItems);
        check(m,"NPC",showNpcs);
        check(m,t("NPC paths"),showRoutes);
        check(m,t("Wrap"),findChild<QCheckBox*>("wrap"));
        auto panelsMenu=m->addMenu(t("Panels"));
        panelsMenu->setObjectName("panelMenu");
        panelsMenu->setEnabled(onMap() && !expandScript->isChecked());
        for (auto dock:{catalogDock,tilesDock,eventsDock,scriptDock})
            panelsMenu->addAction(dock->toggleViewAction());
        panelsMenu->addSeparator();
        for (auto bar:{drawBar,overlayBar,displayBar}) panelsMenu->addAction(bar->toggleViewAction());
        panelsMenu->addSeparator();
        command(panelsMenu,t("Reset layout"),[this]{resetLayout();});
        auto focus=command(m,t("Map focus")+"\tF11",[this]{toggleFocus();},onMap());
        focus->setObjectName("mapFocus");
        focus->setCheckable(true);
        focus->setChecked(!focusLayout.isEmpty());
        m->addSeparator();
        auto modes=m->addMenu(t("Overlay"));
        for (auto b:overlay->buttons()) check(modes,b->text(),b);
        auto items=m->addMenu(t("Item overlay"));
        for (auto b:itemOverlay->buttons()) check(items,b->text(),b);
        auto layers=m->addMenu(t("Visible"));
        layers->setEnabled(onMap());
        for (auto b:visible) check(layers,b->text(),b);
        options(m,t("Tile view"),tileMode);
        m->addSeparator();
        command(m,t("Zoom in"),[this]{zoom(canvas->scale()+1);},onMap());
        command(m,t("Zoom out"),[this]{zoom(canvas->scale()-1);},onMap());
        command(m,t("Fit to view"),[this]{zoom(0);},onMap());
    });
    menu("Map","mapMenu",[=](QMenu *m){
        mapTools(m);
        auto layers=m->addMenu(t("Active layer"));
        for (auto b:layer->buttons()) check(layers,b->text(),b);
        command(m,t("Day"),[this]{palette->setCurrentIndex(0);});
        command(m,t("Night"),[this]{palette->setCurrentIndex(1);},palette->isEnabled());
        m->addSeparator();
        action(m,"Duplicate layout","duplicateLayout");
        action(m,"Expand map","extendLayout");
        command(m,t("Undo expansion"),[this]{restoreExtension(false);},!smallerLayout.isEmpty())
            ->setObjectName("undoExpansion");
        command(m,t("Redo expansion"),[this]{restoreExtension(true);},!largerLayout.isEmpty())
            ->setObjectName("redoExpansion");
        action(m,"Remove layout","removeLayout");
        m->addSeparator();
        action(m,"Add scene","addScene");
        action(m,"Remove scene","removeScene");
        action(m,"Return to base","base");
    });
    menu("Events","eventsMenu",[=](QMenu *m){
        command(m,t("Search scripts"),[this]{
            findChild<QTabWidget*>("catalog")->setCurrentIndex(1);
            search->setFocus();
        });
        action(m,"New event","newEvent");
        action(m,"Set event","setEvent");
        action(m,"Unbind","unbindRow");
        action(m,"Delete event","removeEvent");
    });
    menu("Playback","playbackMenu",[=](QMenu *m){
        auto player=onMap()?mainPlayer:routePage->findChild<RoutePlayer*>();
        if (!player) return;
        auto play=player->findChild<QPushButton*>(onMap()?"walkMain":"playRoute");
        command(m,play->text(),[play]{play->click();},play->isEnabled());
        auto stop=player->findChild<QPushButton*>("stopPlayback");
        command(m,t("Stop"),[stop]{stop->click();},stop->isEnabled());
        check(m,t("Loop"),player->findChild<QCheckBox*>("loopPlayback"));
        options(m,t("Playback speed"),player->findChild<QComboBox*>("previewRate"));
        m->addSeparator();
        command(m,t("All NPCs"),[this]{allSchedules->click();},onMap());
        command(m,t("Clear selection"),[this]{returnToGroup();},onMap());
        command(m,t("Edit route"),[this]{pages->setCurrentIndex(1);},onMap() && pages->isTabEnabled(1));
        command(m,t("Map"),[this]{pages->setCurrentIndex(0);},!onMap());
    });
    menu("Preferences","preferencesMenu",[=](QMenu *m){
        options(m,t("Interface"),languageBox);
        options(m,t("Game region"),regionBox);
        if (localizationBox->isEnabled()) options(m,t("Game text"),localizationBox);
        m->addSeparator();
        auto remember=m->addAction(t("Remember recent projects"));
        remember->setObjectName("rememberRecent");
        remember->setCheckable(true);
        remember->setChecked(editorSettings().value(rememberKey,true).toBool());
        connect(remember,&QAction::triggered,this,[](bool on){editorSettings().setValue(rememberKey,on);});
        command(m,t("Open settings folder"),[]{
            const auto dir=QFileInfo(editorSettings().fileName()).absolutePath();
            if (QDir().mkpath(dir)) QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
        });
        command(m,t("Reset layout"),[this]{resetLayout();},onMap());
    });
    connect(pages,&QTabWidget::currentChanged,this,&Editor::syncMenus);
    syncMenus();
}

void Editor::syncMenus()
{
    const bool onMap=pages->currentIndex()==0;
    for (auto key:{"mapMenu","eventsMenu"}) findChild<QMenu*>(key)->setEnabled(onMap && !project.root.isEmpty());
    findChild<QMenu*>("playbackMenu")->setEnabled(!project.root.isEmpty());
    for (auto key:{"preferencesMenu","viewMenu"}) findChild<QMenu*>(key)->setEnabled(onMap);
}
