#include "editor.h"
#include "mapextras.h"
#include "mapfixtures.h"
#include "preferences.h"
#include "scheduleroute.h"

#include <QtTest>
#include <QtWidgets>

// Observe the popup at show time. Native Windows focus changes can dismiss
// the menu before a delayed poll of activePopupWidget() runs.
class MenuProbe final : public QObject {
public:
    int count=0;
    MenuProbe() { qApp->installEventFilter(this); }
    ~MenuProbe() override { qApp->removeEventFilter(this); }
    bool eventFilter(QObject *object,QEvent *event) override {
        if (event->type()==QEvent::Show) {
            if (auto menu=qobject_cast<QMenu*>(object)) {
                count=menu->actions().size();
                QTimer::singleShot(0,menu,&QMenu::close);
            }
        }
        return false;
    }
};

class EditorTest : public QObject
{
    Q_OBJECT
    // Qt 5 mouseMove can coalesce cursor warps and lose corners of a drag.
    static void dragTo(QWidget *target,const QPoint &point)
    {
        QMouseEvent move(QEvent::MouseMove,point,target->mapToGlobal(point),
                         Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(target,&move);
    }

    static QList<QTreeWidgetItem*> schedule(QTreeWidget *tree,const QString &id,int index=-1)
    {
        QList<QTreeWidgetItem*> result;
        for (int i=0;i<tree->topLevelItemCount();++i) {
            auto row=tree->topLevelItem(i);
            if (row->data(0,Qt::UserRole+4)==id && (index<0 || row->data(0,Qt::UserRole+6).toInt()==index))
                result<<row;
        }
        return result;
    }
    static QByteArray readFile(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
private slots:
    void doorNavigation()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        const auto root=qEnvironmentVariable("FOMT_SOURCE");
        Editor ui;
        QVERIFY(ui.openProject(root,"jp","supermarket"));
        auto rows=ui.findChild<QTreeWidget*>("scenes");
        auto maps=ui.findChild<QTreeWidget*>("layouts");
        auto scripts=ui.findChild<QComboBox*>("scripts");
        QVERIFY(rows && maps && scripts);
        QList<QTreeWidgetItem*> door;
        for (int i=0;i<rows->topLevelItemCount();++i) {
            auto item=rows->topLevelItem(i);
            if (item->toolTip(0).startsWith("DOOR_")) door<<item;
        }
        QCOMPARE(door.size(),2);
        door.first()->setCheckState(0,Qt::Checked);
        emit rows->itemDoubleClicked(door.first(),1);
        const auto script=scripts->currentText();
        QVERIFY(script.contains("EnterSupermarketBackRoom"));
        door.last()->setCheckState(0,Qt::Checked);
        QCOMPARE(door.first()->checkState(0),Qt::Unchecked);
        maps->setCurrentItem(maps->topLevelItem(0));
        auto catalog=ui.findChild<QTreeWidget*>("allEvents");
        auto matches=catalog->findItems(script.mid(12,5),Qt::MatchStartsWith);
        QCOMPARE(matches.size(),1);
        emit catalog->itemClicked(matches.first(),0);
        QCOMPARE(maps->currentItem()->data(1,Qt::UserRole).toString(),QString("supermarket"));
        QCOMPARE(scripts->currentText(),script);
    }

    void layoutNavigation()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        const auto root=qEnvironmentVariable("FOMT_SOURCE");
        Editor ui;
        QVERIFY(ui.openProject(root,"jp"));
        auto list=ui.findChild<QTreeWidget*>("layouts");
        QVERIFY(list && list->topLevelItemCount()>1);
        const auto last=list->topLevelItemCount()-1;
        list->setCurrentItem(list->topLevelItem(last));
        const auto name=list->currentItem()->data(1,Qt::UserRole).toString();
        QVERIFY(!name.isEmpty());
        QVERIFY(ui.openProject(root,"us",name));
        QCOMPARE(list->currentItem()->data(1,Qt::UserRole).toString(),name);
    }

    void utf8Settings()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QFile file(tmp.filePath("settings.ini"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(u8"[General]\nproject=牧场\n");
        file.close();
        {
            EditorSettings settings(file.fileName(),QSettings::IniFormat);
            QCOMPARE(settings.value("project").toString(),QString("牧场"));
            settings.setValue("map",QString("樵夫之家"));
        }
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains(u8"樵夫之家"));
    }

    void externalLanguages()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        Language empty(temp.path());
        empty.set("zh-CN");
        QCOMPARE(empty.code(),QString("en"));
        QCOMPARE(empty("File"),QString("File"));
        QCOMPARE(empty.mapName("custom_map"),QString("custom_map"));
        auto write=[&](QString name,QByteArray data) {
            QFile file(temp.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(data),data.size());
        };
        write("messages.en.json",R"({"File":"File","Open":"Open file"})");
        write("community.ui.pt-br.json",R"({"@name":"Português","File":"Arquivo","Open":"  ","Save":null,"Map %1":"Mapa","%1 %2":"%2 %1"})");
        write("custom.xx.json",R"({"@name":"English","File":"X"})");
        write("broken.fr.json","[");
        write("readme.json","{}");
        Language packs(temp.path());
        QCOMPARE(packs.codes().size(),3);
        QCOMPARE(packs.name("xx"),QString("xx"));
        packs.set("pt-BR");
        QCOMPARE(packs.name(packs.code()),QString("Português"));
        QCOMPARE(packs("File"),QString("Arquivo"));
        QCOMPARE(packs("Open"),QString("Open file"));
        QCOMPARE(packs("Save"),QString("Save"));
        QCOMPARE(packs("Map %1"),QString("Map %1"));
        QCOMPARE(packs("%1 %2"),QString("%2 %1"));
        packs.set("fr");
        QCOMPARE(packs.code(),QString("en"));
        QCOMPARE(packs("File"),QString("File"));
    }

    void customLanguageMenu()
    {
        QTemporaryFile pack(QCoreApplication::applicationDirPath()+"/language/test-XXXXXX.pt-br.json");
        QVERIFY(pack.open());
        // Linux may keep temporary files anonymous until a name is requested.
        QVERIFY(!pack.fileName().isEmpty());
        QVERIFY(pack.write(R"({"@name":"Português","File":"Arquivo"})")>0);
        pack.close();
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        Editor ui("pt-br");
        auto bar=ui.menuBar();
        auto languages=ui.findChild<QComboBox*>("language");
        QCOMPARE(languages->currentText(),QString("Português"));
        QCOMPARE(bar->actions().first()->text(),QString("Arquivo"));
        auto prefs=bar->findChild<QMenu*>("preferencesMenu");
        emit prefs->aboutToShow();
        auto menu=prefs->findChild<QMenu*>("menu_language");
        QVERIFY(menu);
        QCOMPARE(menu->actions().size(),languages->count());
        languages->setCurrentIndex(languages->findData("zh_CN"));
        QCOMPARE(bar->actions().first()->text(),QString("文件"));
        languages->setCurrentIndex(languages->findData("pt_BR"));
        QCOMPARE(bar->actions().first()->text(),QString("Arquivo"));
        Editor reopened;
        QCOMPARE(reopened.menuBar()->actions().first()->text(),QString("Arquivo"));
    }

    void mapScopes()
    {
        auto map=[](const QString &s){return SourceEdit::mapAtReference(s,s.size());};
        QCOMPARE(map("switch (x) { case MAP_FOREST: switch(y) { case 3: // case MAP_FARM:\n f("),QString("MAP_FOREST"));
        QCOMPARE(map("case MAP_CHURCH: { /* case MAP_LIBRARY_1F: */ f(\"case MAP_FARM:\", "),QString("MAP_CHURCH"));
        QCOMPARE(map("if (GetEntityMapId(ENTITY_MARY) == MAP_LIBRARY_1F) { f("),QString("MAP_LIBRARY_1F"));
        QCOMPARE(map("ChangeMap(MAP_FARM, X(4), Y(5)); f("),QString("MAP_FARM"));
        QVERIFY(map("switch(x) {case MAP_FARM: case MAP_CHURCH: f(").isEmpty());
        QVERIFY(map("switch(x) {case MAP_FARM: f(); default: f(").isEmpty());
        QVERIFY(map("switch(x) {case MAP_FARM: f();} f(").isEmpty());
    }

    void scriptMapNavigation()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        Editor ui("zh_CN");
        ui.resize(1380,880);
        ui.show();
        QVERIFY(ui.openProject(qEnvironmentVariable("FOMT_SOURCE"),"jp","farm","zh-cn"));
        auto script=ui.findChild<SourceEdit*>("source");
        auto text=ui.findChild<SourceEdit*>("regional");
        auto maps=ui.findChild<QTreeWidget*>("layouts");
        const QString symbol="EventScript_1008_NPCEvent_Karen_DialogueAndGiftResponses";
        const QString variable="gText_NPCEvent_Karen_DialogueAndGiftResponses_UnmarriedGotzHouseFirstConversation";
        emit script->follow(symbol);
        QVERIFY(script->toolTip().contains(symbol));
        text->moveCursor(QTextCursor::Start);
        QVERIFY(text->find(variable));
        text->centerCursor();
        QCoreApplication::processEvents();
        const auto hit=text->cursorRect().center()-QPoint(5,0);
        QTest::mouseDClick(text->viewport(),Qt::LeftButton,{},hit);
        QCOMPARE(maps->currentItem()->toolTip(1),QString("gotz_house"));
        QCOMPARE(script->textCursor().selectedText(),variable);
        QVERIFY(text->toolTip().contains(symbol));
        QVERIFY(script->toolTip().contains(symbol));
        auto jump=ui.findChild<QPushButton*>("jumpBack");
        QVERIFY(jump && jump->isVisible() && jump->isEnabled());
        QVERIFY(jump->toolTip().contains("farm"));
        QVERIFY(ui.findChild<QPushButton*>("sourceBack")->isEnabled());
        const auto shots=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
        if (!shots.isEmpty()) QVERIFY(ui.grab().save(shots+"/karen-map.png"));
        jump->click();
        QVERIFY(!jump->isEnabled() && !ui.findChild<QPushButton*>("back")->isEnabled());
        QCOMPARE(maps->currentItem()->toolTip(1),QString("farm"));
        script->moveCursor(QTextCursor::End);
        script->insertPlainText("// pending");
        text->moveCursor(QTextCursor::End);
        text->insertPlainText("// translated");
        const int cursor=text->textCursor().position();
        emit script->follow("MAP_GOTZ_HOUSE");
        QCOMPARE(maps->currentItem()->toolTip(1),QString("gotz_house"));
        QCOMPARE(text->textCursor().position(),cursor);
        QVERIFY(script->modified() && text->modified());
        QVERIFY(script->document()->isUndoAvailable() && text->document()->isUndoAvailable());
        script->undo();
        text->undo();
        maps->setCurrentItem(maps->topLevelItem(0));
        QCOMPARE(maps->currentItem()->toolTip(1),QString("farm"));
        QVERIFY(!script->toolTip().isEmpty() && !script->toolTip().contains(symbol));
    }

    void localizedNames()
    {
        Project p;
        p.root=QDir(qEnvironmentVariable("FOMT_SOURCE")).canonicalPath();
        Language ui;
        ui.set("de");
        GameNames names;
        p.region="us";
        names.load(p);
        QCOMPARE(names.actor("lou"),QString("Lu"));
        p.localization="us";
        names.load(p);
        QCOMPARE(names.actor("lou"),QString("Ruby"));
        QCOMPARE(names.season(2,ui),QString("Fall"));
        p.localization="zh-cn";
        names.load(p);
        QCOMPARE(names.actor("gotz"),QString("哥茨"));
        QCOMPARE(names.actor("harris"),QString("哈里斯"));
        QCOMPARE(names.actor("karen"),QString("卡莲"));
        QCOMPARE(names.season(0,ui),QString("春"));
        QCOMPARE(names.item("MOON_DROP",ui),QString("月泪草"));
        QCOMPARE(names.item("BLUE_GRASS",ui),QString("蓝色草"));
        QCOMPARE(names.layout("rose_square_winter",ui),QString("玫瑰广场 (Winter)"));
        QCOMPARE(names.layout("supermarket",ui),QString("杂货店"));
        QCOMPARE(names.layout("custom_map",ui),QString("custom_map"));
    }

    void actorResources()
    {
        Actors actors;
        actors.load(qEnvironmentVariable("FOMT_SOURCE"));
        QCOMPARE(actors.scripts.size(),32);
        QCOMPARE(actors.frames.size(),actors.scripts.size());
        QCOMPARE(actors.walking.size(),actors.scripts.size());
        for (const auto &directions:actors.walking) {
            QCOMPARE(directions.size(),4);
            for (const auto &frames:directions) QVERIFY(!frames.isEmpty());
        }
        QVERIFY(actors.walking.value("mary").first().size()>1);
        for (auto iter=actors.frames.cbegin();iter!=actors.frames.cend();++iter) {
            QCOMPARE(iter.value().size(),4);
            for (const auto &frame:iter.value()) {
                QVERIFY2(!frame.isNull(),qPrintable(iter.key()));
                int opaque=0;
                for (int row=0;row<frame.height();++row)
                    for (int col=0;col<frame.width();++col)
                        if (qAlpha(frame.pixel(col,row))) ++opaque;
                QVERIFY2(opaque>20,qPrintable(iter.key()));
            }
        }
    }

    void docking()
    {
        QTemporaryDir tmp;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        auto root=qEnvironmentVariable("FOMT_SOURCE");
        {
            Editor ui("zh_CN");
            ui.resize(1380,880);
            ui.show();
            QVERIFY(ui.openProject(root,"jp","farm"));
            auto workspace=ui.findChild<QMainWindow*>("mapWorkspace");
            auto dock=[&](QString name){return workspace->findChild<QDockWidget*>(name);};
            auto script=dock("scriptDock"),tiles=dock("tilesDock"),events=dock("eventsDock");
            auto nav=dock("catalogDock");
            auto view=ui.findChild<QScrollArea*>("canvasView");
            QVERIFY(nav && script && tiles && events);
            QTest::qWait(100);
            QCOMPARE(workspace->dockWidgetArea(script),Qt::BottomDockWidgetArea);
            const auto initial=view->size();
            qInfo()<<"Canvas"<<initial<<"Window"<<ui.size();
            const auto shots=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            if (!shots.isEmpty()) QVERIFY(ui.grab().save(shots+"/default.png"));
            auto expand=ui.findChild<QPushButton*>("expandScript");
            auto tabs=ui.findChild<QTabWidget*>("catalog");
            auto region=ui.findChild<QComboBox*>("region");
            auto source=ui.findChild<SourceEdit*>("source");
            auto items=ui.findChild<QTreeWidget*>("allEvents");
            tabs->setCurrentIndex(1);
            expand->click();
            QTRY_VERIFY(items->isVisible() && region->isVisible() && source->isVisible() && !view->isVisible());
            QVERIFY(ui.findChild<QComboBox*>("language")->isVisible());
            QVERIFY(!script->isFloating());
            auto event=items->findItems("0165_",Qt::MatchStartsWith).value(0);
            QVERIFY(event);
            items->setCurrentItem(event);
            emit items->itemClicked(event,0);
            QVERIFY(source->toPlainText().contains("MAP_HORSE_STABLE"));
            event=items->findItems("0005_",Qt::MatchStartsWith).value(0);
            QVERIFY(event);
            items->setCurrentItem(event);
            emit items->itemClicked(event,0);
            QCoreApplication::processEvents();
            const auto offset=items->verticalScrollBar()->value();
            const auto link=ui.findChild<QComboBox*>("eventLinks")->currentText();
            region->setCurrentText("US");
            QCoreApplication::processEvents();
            QCOMPARE(region->currentText(),QString("US"));
            QVERIFY(items->isVisible() && region->isVisible() && source->isVisible() && !view->isVisible());
            QVERIFY(items->currentItem() && items->currentItem()->text(0).startsWith("0005_"));
            QCOMPARE(items->verticalScrollBar()->value(),offset);
            QCOMPARE(ui.findChild<QComboBox*>("eventLinks")->currentText(),link);
            QVERIFY(ui.findChild<SourceEdit*>("regional")->toolTip().contains("/text/us/"));
            if (!shots.isEmpty()) QVERIFY(ui.grab().save(shots+"/expanded.png"));
            expand->click();
            QTRY_VERIFY(view->isVisible() && items->isVisible() && source->isVisible());
            QVERIFY(script->titleBarWidget() && script->widget() && nav->widget());
            QVERIFY(ui.openProject(root,"jp","farm"));
            tabs->setCurrentIndex(0);
            auto languages=ui.findChild<QComboBox*>("language");
            for (QString lang:{"de","en","ja","zh_CN"}) {
                languages->setCurrentIndex(languages->findData(lang));
                QCoreApplication::processEvents();
                if (!shots.isEmpty()) QVERIFY(ui.grab().save(shots+"/layout-"+lang+".png"));
                QVERIFY(view->width()>400);
            }
            auto draw=workspace->findChild<QToolBar*>("drawBar");
            workspace->addToolBar(Qt::LeftToolBarArea,draw);
            QCOMPARE(workspace->toolBarArea(draw),Qt::LeftToolBarArea);
            workspace->tabifyDockWidget(tiles,events);
            QVERIFY(workspace->tabifiedDockWidgets(tiles).contains(events));
            script->setFloating(true);
            QVERIFY(script->isFloating());
            nav->toggleViewAction()->trigger();
            QVERIFY(nav->isHidden());
            expand->click();
            QTRY_VERIFY(tabs->isVisible() && region->isVisible() && source->isVisible());
            QCOMPARE(source->window(),static_cast<QWidget*>(&ui));
            expand->click();
            QTRY_VERIFY(script->isVisible() && script->isFloating() && nav->isHidden());
            auto menu=ui.menuBar()->findChild<QMenu*>("viewMenu");
            emit menu->aboutToShow();
            auto focus=menu->findChild<QAction*>("mapFocus");
            QVERIFY(focus);
            focus->trigger();
            QTRY_VERIFY(view->width()>initial.width() && view->height()>initial.height());
            QVERIFY(tiles->isHidden() && events->isHidden() && script->isHidden());
            QVERIFY(draw->isHidden());
            if (!shots.isEmpty()) QVERIFY(ui.grab().save(shots+"/focus.png"));
            focus->trigger();
            QCOMPARE(workspace->toolBarArea(draw),Qt::LeftToolBarArea);
            QVERIFY(script->isFloating() && !script->isHidden() && nav->isHidden());
            script->hide();
            QVERIFY(ui.openProject(root,"us","forest"));
            QVERIFY(script->isHidden());
            script->show();
            QVERIFY(ui.close());
        }
        Editor ui("en");
        ui.show();
        auto script=ui.findChild<QDockWidget*>("scriptDock");
        QVERIFY(!script->isVisible());
        QVERIFY(ui.openProject(root,"jp","farm"));
        QTRY_VERIFY(script->isFloating() && script->isVisible());
        auto catalog=ui.findChild<QDockWidget*>("catalogDock");
        QVERIFY(catalog->isHidden());
        auto prefs=ui.menuBar()->findChild<QMenu*>("preferencesMenu");
        emit prefs->aboutToShow();
        prefs->actions().last()->trigger();
        QVERIFY(!script->isFloating() && !catalog->isHidden());
        QVERIFY(ui.close());
    }

    void preferences()
    {
        QTemporaryDir tmp;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        auto game=qEnvironmentVariable("FOMT_SOURCE");
        auto shots=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
        {
            Editor editor("en");
            editor.resize(1380,880);
            editor.show();
            auto bar=editor.menuBar();
            QCOMPARE(bar->actions().size(),7);
            auto prefs=bar->findChild<QMenu*>("preferencesMenu");
            emit prefs->aboutToShow();
            auto languages=prefs->findChild<QMenu*>("menu_language");
            QVERIFY(languages);
            languages->actions().first()->trigger();
            QCOMPARE(bar->actions().first()->text(),QString("文件"));
            auto view=bar->findChild<QMenu*>("viewMenu");
            emit view->aboutToShow();
            auto grid=view->findChild<QAction*>("menu_grid");
            QVERIFY(grid && grid->isChecked());
            grid->trigger();
            QVERIFY(!editor.findChild<QCheckBox*>("grid")->isChecked());
            QVERIFY(editor.openProject(game,"us","farm"));
            QVERIFY(bar->findChild<QMenu*>("mapMenu")->isEnabled());
            editor.findChild<QCheckBox*>("loopPlayback")->click();
            QVERIFY(!editor.findChild<QCheckBox*>("loopPlayback")->isChecked());
            editor.findChild<QCheckBox*>("showNpcs")->click();
            editor.findChild<QCheckBox*>("showRoutes")->click();
            editor.findChild<QCheckBox*>("wrap")->click();
            editor.findChild<QComboBox*>("tileMode")->setCurrentIndex(2);
            editor.findChild<QButtonGroup*>("overlay")->button(1)->click();
            editor.findChild<QButtonGroup*>("itemOverlay")->button(2)->click();
            editor.findChild<QButtonGroup*>("layer")->button(1)->click();
            editor.findChild<QCheckBox*>("visible2")->click();
            editor.findChild<QComboBox*>("groupSpan")->setCurrentIndex(1);
            editor.findChild<QComboBox*>("previewRate")->setCurrentIndex(3);
            auto canvas=editor.findChild<Canvas*>("canvas");
            emit canvas->requestZoom(1,QPoint(0,0));
            QCOMPARE(canvas->scale(),3);
            editor.findChild<SourceEdit*>("source")->scaleBy(2);
            editor.findChild<QComboBox*>("region")->setCurrentText("DE");
            QCOMPARE(QSettings().value("projects/recent").toList().size(),1);
            QVERIFY(editor.close());
        }
        {
            Editor editor;
            editor.show();
            QTest::qWait(80);
            QVERIFY(editor.findChild<QPushButton*>("openBlank")->isVisible());
            QVERIFY(editor.findChild<QTreeWidget*>("layouts")->topLevelItemCount()==0);
            auto file=editor.menuBar()->findChild<QMenu*>("fileMenu");
            QCOMPARE(file->title(),QString("文件"));
            emit file->aboutToShow();
            auto recent=file->findChild<QMenu*>("recentProjects");
            QVERIFY(recent && recent->actions().first()->text().contains("[DE]"));
            QCOMPARE(recent->actions().first()->data().toString(),QDir(game).canonicalPath());
            recent->actions().first()->trigger();
            QCOMPARE(editor.findChild<QComboBox*>("region")->currentText(),QString("DE"));
            QVERIFY(!editor.findChild<QCheckBox*>("grid")->isChecked());
            QVERIFY(!editor.findChild<QCheckBox*>("showNpcs")->isChecked());
            QVERIFY(editor.findChild<QCheckBox*>("showRoutes")->isChecked());
            QVERIFY(!editor.findChild<QCheckBox*>("wrap")->isChecked());
            QCOMPARE(editor.findChild<QComboBox*>("tileMode")->currentIndex(),2);
            QCOMPARE(editor.findChild<QButtonGroup*>("overlay")->checkedId(),1);
            QCOMPARE(editor.findChild<QButtonGroup*>("itemOverlay")->checkedId(),2);
            QCOMPARE(editor.findChild<QButtonGroup*>("layer")->checkedId(),1);
            QVERIFY(!editor.findChild<QCheckBox*>("visible2")->isChecked());
            QCOMPARE(editor.findChild<QComboBox*>("groupSpan")->currentIndex(),1);
            QCOMPARE(editor.findChild<QComboBox*>("previewRate")->currentIndex(),3);
            QVERIFY(!editor.findChild<QCheckBox*>("loopPlayback")->isChecked());
            QCOMPARE(editor.findChild<Canvas*>("canvas")->scale(),3);
            QCOMPARE(editor.findChild<SourceEdit*>("source")->zoomLevel(),2);
            auto view=editor.menuBar()->findChild<QMenu*>("viewMenu");
            auto bar=editor.menuBar();
            QTest::mouseClick(bar,Qt::LeftButton,{},bar->actionGeometry(view->menuAction()).center());
            QTRY_VERIFY(view->isVisible());
            QTest::qWait(100);
            if (!shots.isEmpty()) {
                auto picture=editor.grab();
                QPainter painter(&picture);
                painter.drawPixmap(editor.mapFromGlobal(view->pos()),view->grab());
                painter.end();
                QVERIFY(picture.save(shots+"/menu.png"));
            }
            auto toggle=view->findChild<QAction*>("menu_grid");
            QVERIFY(toggle && !toggle->isChecked());
            QTest::mouseClick(view,Qt::LeftButton,{},view->actionGeometry(toggle).center());
            QTRY_VERIFY(editor.findChild<QCheckBox*>("grid")->isChecked());
            emit file->aboutToShow();
            file->findChild<QAction*>("clearRecent")->trigger();
            auto prefs=editor.menuBar()->findChild<QMenu*>("preferencesMenu");
            emit prefs->aboutToShow();
            prefs->findChild<QAction*>("rememberRecent")->trigger();
            editor.findChild<QComboBox*>("region")->setCurrentText("JP");
            QVERIFY(QSettings().value("projects/recent").toList().isEmpty());
            QVERIFY(!QSettings().value("projects/remember").toBool());
            QVERIFY(editor.close());
        }
    }

    void groupPlayback()
    {
        QTemporaryDir tmp;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        Editor editor("zh_CN");
        editor.resize(1380,880);
        editor.show();
        QVERIFY(editor.openProject(qEnvironmentVariable("FOMT_SOURCE"),"jp","mothers_hill_middle"));
        editor.findChild<QTabWidget*>("catalog")->setCurrentIndex(2);
        auto canvas=editor.findChild<Canvas*>("canvas");
        auto player=editor.findChild<QWidget*>("mapPlayer");
        auto play=player->findChild<QPushButton*>("walkMain");
        auto slider=player->findChild<QSlider*>("timeline");
        auto loop=player->findChild<QCheckBox*>("loopPlayback");
        auto speed=player->findChild<QComboBox*>("previewRate");
        auto paths=editor.findChild<QCheckBox*>("showRoutes");
        auto routes=editor.findChild<QTreeWidget*>("routes");
        QVERIFY(!routes->currentItem());
        QVERIFY(play->isVisible() && play->isEnabled() && loop->isChecked());
        QCOMPARE(slider->maximum(),1500);
        paths->click();
        play->click();
        QTRY_VERIFY(slider->value()>3);
        play->click();
        auto frozen=slider->value();
        auto people=canvas->visibleActors();
        QTest::qWait(100);
        QCOMPARE(slider->value(),frozen);
        QVERIFY(people.size()>=2);
        QVERIFY(canvas->pathCount()>=2);
        auto view=editor.findChild<QScrollArea*>("canvasView")->viewport();
        int inView=0;
        for (const auto &person:people) {
            QVERIFY(routes->topLevelItem(person.row)->background(0).style()!=Qt::NoBrush);
            if (view->rect().contains(canvas->mapTo(view,(person.position-QPoint(0,16))*canvas->scale())))
                ++inView;
        }
        QVERIFY(inView>=2);
        QSet<QString> names;
        for (const auto &person:people)
            names<<routes->topLevelItem(person.row)->data(0,Qt::UserRole+4).toString();
        QCOMPARE(names.size(),people.size());
        slider->setValue(frozen+36);
        int moved=0;
        for (const auto &person:people)
            for (const auto &later:canvas->visibleActors())
                if (later.row==person.row && later.position!=person.position) ++moved;
        QVERIFY(moved>=2);
        const auto dir=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
        if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/group.png"));
        int position=slider->value();
        auto candidate=canvas->visibleActors().first().row;
        emit routes->itemClicked(routes->topLevelItem(candidate),0);
        auto all=editor.findChild<QPushButton*>("allNpcs");
        QVERIFY(all->isVisible());
        QCOMPARE(canvas->visibleActors().size(),people.size());
        QVERIFY(canvas->visibleActors().last().focused);
        QVERIFY(canvas->pathCount()>=2);
        all->click();
        QCOMPARE(slider->value(),position);
        paths->click();
        QCOMPARE(slider->value(),position);
        QCOMPARE(canvas->pathCount(),0);
        player->findChild<QPushButton*>("slower")->click();
        QCOMPARE(speed->currentData().toDouble(),0.5);
        play->click();
        QTRY_VERIFY(slider->value()>position);
        player->findChild<QPushButton*>("faster")->click();
        QCOMPARE(speed->currentData().toDouble(),1.);
        QVERIFY(slider->value()>position);
        speed->setCurrentIndex(speed->count()-1);
        slider->setValue(slider->maximum()-5);
        QTRY_VERIFY_WITH_TIMEOUT(slider->value()<500,800);
        loop->click();
        slider->setValue(slider->maximum()-5);
        QTRY_COMPARE_WITH_TIMEOUT(slider->value(),slider->maximum(),800);
        QTest::qWait(80);
        QCOMPARE(slider->value(),slider->maximum());
        player->findChild<QPushButton*>("stopPlayback")->click();
        QCOMPARE(slider->value(),0);
        editor.findChild<QComboBox*>("groupSpan")->setCurrentIndex(0);
        QCOMPARE(slider->maximum(),250);
        editor.findChild<QTimeEdit*>("groupStart")->setTime(QTime(23,59));
        slider->setValue(25);
        QCOMPARE(player->findChild<QLabel*>("elapsedTime")->text(),QString("00:00"));
    }

    void calendarPreview()
    {
        const auto root=qEnvironmentVariable("FOMT_SOURCE");
        ScheduleDate d;
        d.season=0;
        QCOMPARE(d.weekday(),1);
        QCOMPARE(d.choice("mary"),2);
        QCOMPARE(d.choice("may"),1);
        d.weather=1;
        QCOMPARE(d.choice("mary"),3);
        QCOMPARE(d.choice("may"),4);
        d.day=18;
        QVERIFY(d.festival());
        QCOMPARE(d.choice("mary"),8);
        d.spouse="mary";
        d.child=1;
        QCOMPARE(d.choice("mary"),14);
        QCOMPARE(d.choice("child"),2);
        QDir folder(root+"/src");
        const auto schedules=NpcSchedule::read(root,"jp",{"jp","us"});
        int total=schedules.size();
        for (auto file:folder.entryList({"npc_schedule_*.cc"},QDir::Files)) {
            if (file=="npc_schedule_search.cc" || schedules.contains(file.mid(13).chopped(3))) continue;
            QFile input(folder.filePath(file));
            QVERIFY(input.open(QIODevice::ReadOnly));
            const auto tables=ScheduleDate::tables(QString::fromUtf8(input.readAll()));
            QVERIFY2(tables.size()>=2,qPrintable(file));
            QCOMPARE(tables.first(),QString("-"));
            for (int i=1;i<tables.size();++i) QVERIFY2(!tables.at(i).isEmpty(),qPrintable(file));
            auto name=file.mid(13).chopped(3);
            for (int season=0;season<4;++season) for (int day=1;day<=30;++day) {
                d.season=season;
                d.day=day;
                QVERIFY2(d.choice(name)>=0 && d.choice(name)<tables.size(),qPrintable(name));
            }
            ++total;
        }
        QCOMPARE(total,32);
        QTemporaryDir tmp;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        Editor editor("zh_CN");
        editor.resize(1380,880);
        editor.show();
        QVERIFY(editor.openProject(root,"jp","farm"));
        editor.findChild<QTabWidget*>("catalog")->setCurrentIndex(2);
        auto routes=editor.findChild<QTreeWidget*>("routes");
        auto may=schedule(routes,"may",16).value(0);
        QVERIFY(may && !may->isHidden());
        auto bar=editor.findChild<QWidget*>("calendarBar");
        QVERIFY(bar && bar->isVisible());
        QVERIFY(!editor.findChild<QWidget*>("left")->isAncestorOf(bar));
        auto season=bar->findChild<QButtonGroup*>();
        QVERIFY(season && season->buttons().size()==4);
        for (auto button:season->buttons()) QVERIFY(button->isVisible());
        season->button(0)->click();
        QVERIFY(may->isHidden());
        season->button(2)->click();
        editor.findChild<QSpinBox*>("scheduleDay")->setValue(30);
        QVERIFY(!may->isHidden());
        editor.findChild<QCheckBox*>("showRoutes")->click();
        editor.findChild<QTimeEdit*>("groupStart")->setTime(QTime(7,0));
        auto slider=editor.findChild<QWidget*>("mapPlayer")->findChild<QSlider*>("timeline");
        slider->setValue(35);
        QVERIFY(may->background(0).style()!=Qt::NoBrush);
        editor.findChild<QPushButton*>("locateGroup")->click();
        QTest::qWait(100);
        const auto dir=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
        if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/calendar.png"));
        season->button(1)->click();
        QVERIFY(may->isHidden());
        QCOMPARE(slider->value(),35);
        season->button(2)->click();
        auto play=editor.findChild<QPushButton*>("walkMain");
        play->click();
        QTRY_VERIFY(slider->value()>35);
        auto frozen=slider->value();
        editor.findChild<QComboBox*>("scheduleWeather")->setCurrentIndex(1);
        QTRY_VERIFY(slider->value()>frozen);
        play->click();
        bar->findChild<QPushButton*>("allDates")->click();
        QVERIFY(!may->isHidden());
        auto all=editor.findChild<QPushButton*>("allSchedules");
        auto today=editor.findChild<QPushButton*>("todaySchedules");
        auto time=editor.findChild<QCheckBox*>("filterTime");
        auto filter=editor.findChild<QLineEdit*>("filter");
        auto day=editor.findChild<QSpinBox*>("scheduleDay");
        auto canvas=editor.findChild<Canvas*>("canvas");
        auto count=[&]{
            int visible=0;
            for (int i=0;i<routes->topLevelItemCount();++i)
                visible+=!routes->topLevelItem(i)->isHidden();
            return visible;
        };
        const int totalRoutes=routes->topLevelItemCount();
        QCOMPARE(count(),totalRoutes);
        QVERIFY(all->isVisible() && all->isChecked() && !today->isEnabled());
        const auto actors=canvas->visibleActors().size();
        season->button(2)->click();
        day->setValue(3); // Fall festival
        const auto festival=count();
        QVERIFY(today->isChecked() && festival<totalRoutes);
        const auto itemCount=canvas->fieldMarkers().size();
        time->setChecked(true);
        filter->setText("may");
        all->click();
        QCOMPARE(count(),totalRoutes);
        QVERIFY(!time->isChecked() && filter->text().isEmpty());
        QCOMPARE(canvas->visibleActors().size(),actors);
        QCOMPARE(day->value(),3);
        QCOMPARE(season->checkedId(),2);
        QCOMPARE(canvas->fieldMarkers().size(),itemCount);
        QVERIFY(all->isChecked() && today->isEnabled());
        if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/all-npcs.png"));
        today->click();
        QCOMPARE(count(),festival);
        time->setChecked(true);
        filter->setText("may");
        bar->findChild<QPushButton*>("allDates")->click();
        QCOMPARE(count(),totalRoutes);
        QVERIFY(!time->isChecked() && filter->text().isEmpty());
        QVERIFY(all->isChecked() && !today->isEnabled());
    }

    void fieldItems()
    {
        QTemporaryDir tmp;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        Editor editor("zh_CN");
        editor.resize(1380,880);
        editor.show();
        auto root=qEnvironmentVariable("FOMT_SOURCE");
        QVERIFY(editor.openProject(root,"jp","farm"));
        auto catalog=editor.findChild<QTabWidget*>("catalog");
        auto canvas=editor.findChild<Canvas*>("canvas");
        auto bar=editor.findChild<QWidget*>("calendarBar");
        QVERIFY(bar && bar->isVisible());
        QVERIFY(!editor.findChild<QWidget*>("left")->isAncestorOf(bar));
        auto season=bar->findChild<QButtonGroup*>();
        QVERIFY(season && season->buttons().size()==4);
        for (auto button:season->buttons()) QVERIFY(button->isVisible());
        QVERIFY(editor.findChild<QCheckBox*>("showItems")->isChecked());
        QVERIFY(canvas->fieldMarkers().isEmpty());
        FieldIcons icons;
        icons.load(root);
        // When FoMT has been built, compare the decoded BMP ordering with
        // gbagfx's actual 4bpp output. A clean checkout needs no game build.
        QDir archive(root+"/graphics/archives/object_icons");
        const auto files=archive.entryList({"object_icon_tiles_*.4bpp"},QDir::Files,QDir::Name);
        if (files.size()==16) {
            QByteArray raw;
            for (auto file:files) {
                QFile input(archive.filePath(file));
                QVERIFY(input.open(QIODevice::ReadOnly));
                raw+=input.readAll();
            }
            const QHash<QString,int> firstTile={
                {"BAMBOO_SHOOT",84}, {"WILD_GRAPES",877}, {"MUSHROOM",869}, {"POISONOUS_MUSHROOM",685},
                {"TRUFFLE",805}, {"BLUE_GRASS",226}, {"GREEN_GRASS",226}, {"RED_GRASS",226},
                {"YELLOW_GRASS",226}, {"ORANGE_GRASS",226}, {"PURPLE_GRASS",226}, {"INDIGO_GRASS",226},
                {"WHITE_GRASS",226}, {"APPLE",4}, {"MOON_DROP",865},
                {"PINK_CAT",971}, {"MAGIC_BLUE",773}, {"TOY",1542}
            };
            for (const auto &kind:firstTile.keys()) {
                const auto icon=icons.images[0].value(kind);
                QCOMPARE(icon.size(),QSize(16,16));
                QByteArray packed;
                for (int tile=0;tile<4;++tile) for (int y=0;y<8;++y) {
                    const auto row=icon.constScanLine(tile/2*8+y)+tile%2*8;
                    for (int x=0;x<8;x+=2) packed+=char(row[x]|(row[x+1]<<4));
                }
                QVERIFY2(packed==raw.mid(32*firstTile.value(kind),128),qPrintable(kind));
            }
        }
        for (const auto &images:icons.images) {
            QCOMPARE(images.size(),18);
            for (const auto &image:images) {
                QCOMPARE(image.size(),QSize(16,16));
                QVERIFY(image.hasAlphaChannel());
            }
        }
        catalog->setCurrentIndex(3);
        season->button(2)->click();
        QCOMPARE(canvas->fieldMarkers().size(),3);
        QCOMPARE(canvas->fieldMarkers().at(1).area,QRect(126,392,16,16));
        QCOMPARE(canvas->fieldMarkers().at(1).tiles(),QRect(120,392,16,16));
        QCOMPARE(canvas->fieldMarkers().at(1).sprite.size(),QSize(16,16));
        auto palette=editor.findChild<QComboBox*>("palette");
        const auto day=canvas->fieldMarkers().first().sprite;
        palette->setCurrentIndex(1);
        QVERIFY(canvas->fieldMarkers().first().sprite!=day);
        palette->setCurrentIndex(0);
        editor.findChild<QCheckBox*>("showNpcs")->setChecked(false);
        QTest::mouseClick(canvas,Qt::LeftButton,{},QPoint(127,395)*canvas->scale());
        auto info=editor.findChild<QLabel*>("fieldInfo");
        QVERIFY(info->text().contains("りんご") && info->text().contains("拾取"));
        editor.findChild<QPushButton*>("takeItem")->click();
        QCOMPARE(canvas->fieldMarkers().size(),2);
        editor.findChild<QPushButton*>("resetItems")->click();
        QCOMPARE(canvas->fieldMarkers().size(),3);
        QVERIFY(editor.openProject(root,"jp","mothers_hill_middle"));
        catalog->setCurrentIndex(3);
        bar->findChild<QPushButton*>("allDates")->click();
        QCOMPARE(canvas->fieldMarkers().size(),30);
        season->button(1)->click();
        QCOMPARE(canvas->fieldMarkers().size(),35);
        season->button(2)->click();
        QCOMPARE(canvas->fieldMarkers().size(),33);
        season->button(3)->click();
        QCOMPARE(canvas->fieldMarkers().size(),12);
        QCOMPARE(season->checkedId(),3);
        auto maps=editor.findChild<QTreeWidget*>("layouts");
        QVERIFY(maps->currentItem()->data(1,Qt::UserRole).toString().contains("winter"));
        for (const auto &marker:canvas->fieldMarkers()) QCOMPARE(marker.sprite.size(),marker.area.size());
        emit canvas->fieldClicked(QPoint(266,330));
        QVERIFY(info->text().contains("锤子") && info->text().contains("> 7"));
        auto list=editor.findChild<QTreeWidget*>("fieldList");
        emit list->itemClicked(list->currentItem(),0);
        const auto dir=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
        auto shot=[&](QString file){
            QTest::qWait(120);
            if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/"+file+".png"));
        };
        shot("winter");
        season->button(0)->click();
        QVERIFY(!maps->currentItem()->data(1,Qt::UserRole).toString().contains("winter"));
        QSet<QString> scripts;
        for (const auto &marker:canvas->fieldMarkers()) {
            QCOMPARE(marker.sprite.size(),marker.area.size());
            if (!marker.script.isEmpty()) scripts.insert(marker.script.section('_',1,1));
        }
        QCOMPARE(scripts,(QSet<QString>{"0969","0971","0972"}));
        QTest::mouseDClick(canvas,Qt::LeftButton,{},QPoint(266,330)*canvas->scale());
        auto code=editor.findChild<SourceEdit*>("source");
        QVERIFY(code->toPlainText().contains("EventScript_0969_"));
        QVERIFY(editor.findChild<QPushButton*>("fieldScript")->isVisible());
        emit list->itemClicked(list->currentItem(),0);
        shot("items");
        QVERIFY(editor.findChild<QTreeWidget*>("events")->currentItem()->data(1,Qt::UserRole).toString().startsWith("EventScript_0969"));
        auto flowers=list->findItems("ムーンドロップ草",Qt::MatchContains);
        QVERIFY(!flowers.isEmpty());
        list->setCurrentItem(flowers.first());
        emit list->itemClicked(flowers.first(),0);
        shot("flowers");
        emit canvas->fieldClicked(QPoint(266,330));
        emit list->itemClicked(list->currentItem(),0);
        auto itemMode=editor.findChild<QButtonGroup*>("itemOverlay");
        QCOMPARE(itemMode->checkedId(),0);
        auto stone=[&]{
            const int z=canvas->scale();
            return canvas->grab(QRect(264*z,328*z,48*z,32*z)).toImage();
        };
        const auto plain=stone();
        editor.findChild<QPushButton*>("overlay4")->click();
        QCOMPARE(stone(),plain);
        shot("image-only");
        itemMode->button(1)->click();
        const auto blocked=stone();
        QVERIFY(blocked!=plain);
        itemMode->button(2)->click();
        QVERIFY(stone()!=blocked && stone()!=plain);
        editor.findChild<QPushButton*>("overlay0")->click();
        QVERIFY(stone()!=plain);
        shot("interactions");
        itemMode->button(0)->click();
        QCOMPARE(stone(),plain);
        editor.findChild<QCheckBox*>("showItems")->click();
        QVERIFY(!itemMode->button(2)->isEnabled());
        QVERIFY(canvas->fieldMarkers().isEmpty());
    }

    void farmhouseLevels()
    {
        QTemporaryDir tmp;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        Editor editor;
        editor.resize(1380,880);
        editor.show();
        QVERIFY(editor.findChild<QPushButton*>("openBlank")->isVisible());
        QVERIFY(!editor.findChild<QTabWidget*>("workPages")->isVisible());
        const auto folder=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
        if (!folder.isEmpty()) QVERIFY(editor.grab().save(folder+"/blank.png"));
        auto routes=editor.findChild<QTreeWidget*>("routes");
        auto canvas=editor.findChild<Canvas*>("canvas");
        for (int level=0;level<=2;++level) {
            const QString room=level?QString("farmhouse_upgrade_%1").arg(level):"farmhouse";
            QVERIFY(editor.openProject(qEnvironmentVariable("FOMT_SOURCE"),"jp",room));
            QVERIFY(!schedule(routes,"gotz",18+level).isEmpty());
            for (QString name:{"ann","elli","karen","popuri","mary","child"}) {
                QCOMPARE(!schedule(routes,name).isEmpty(),level==2);
                bool drawn=false;
                for (const auto &actor:canvas->visibleActors()) drawn|=routes->topLevelItem(actor.row)->data(0,Qt::UserRole+4)==name;
                QCOMPARE(drawn,level==2);
            }
            if (level<2) continue;
            auto people=editor.findChild<QCheckBox*>("showNpcs");
            auto paths=editor.findChild<QCheckBox*>("showRoutes");
            QCOMPARE(canvas->pathCount(),0);
            paths->click();
            QVERIFY(canvas->pathCount()>1);
            people->click();
            QVERIFY(canvas->visibleActors().isEmpty());
            QVERIFY(canvas->pathCount()>1);
            paths->click();
            QCOMPARE(canvas->pathCount(),0);
            people->click();
            QList<int> shared;
            for (const auto &actor:canvas->visibleActors())
                if (actor.position==QPoint(112,76)) shared<<actor.row;
            QCOMPARE(shared.size(),5);
            {
                MenuProbe popup;
                emit canvas->actorClicked(shared.first());
                QCOMPARE(popup.count,5);
            }
            editor.findChild<QTabWidget*>("catalog")->setCurrentIndex(2);
            QCoreApplication::processEvents();
            const auto dir=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/family.png"));
            auto popuri=schedule(routes,"popuri",19).value(0);
            QVERIFY(popuri);
            auto route=popuri->data(0,Qt::UserRole+8).value<ScheduleRoute>();
            QVERIFY(route.current() || route.load(qEnvironmentVariable("FOMT_SOURCE")+"/src/npc_schedule_popuri.cc",19,
                popuri->data(0,Qt::UserRole+7).toByteArray(),popuri->data(0,Qt::UserRole).value<QPolygon>()));
            QVERIFY(!route.changed());
            QCOMPARE(route.waitFrames(1),120);
        }
    }

    void registrations()
    {
        QTemporaryDir tmp;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        QString game=qEnvironmentVariable("FOMT_SOURCE");
        auto copy=[&](QString path){
            QVERIFY(QDir().mkpath(QFileInfo(tmp.filePath(path)).absolutePath()));
            QVERIFY(QFile::copy(game+'/'+path,tmp.filePath(path)));
        };
        const auto units=graphicsUnits(game);
        for (const auto &path:units) copy(path);
        for (auto path:{"src/map_data.cc","src/map_terrain.cc","include/map_selection.h",
                        "include/constants/maps.h","graphics_file_rules.mk","include/fomt_scripts.h"}) copy(path);
        if (QFileInfo::exists(game+"/data/maps/registry.json")) {
            Project source;
            source.open(game,"jp");
            copy(source.mapSources.registry);
            for (const auto &path:source.mapSources.layoutPaths) copy(path);
            for (const auto &path:source.mapSources.locationPaths) {
                copy(path);
                const auto items=QFileInfo(path).path()+"/field_items.json";
                if (QFileInfo::exists(game+'/'+items)) copy(items);
            }
            for (const auto &path:terrainFiles(source.mapSources)) copy(path);
        }
        QVERIFY(QDir().mkpath(tmp.filePath("data/scripts")));
        for (QString dir:{"data/maps","graphics/maps"}) {
            QDirIterator iter(game+'/'+dir,{"*.inc","*.bmp","*.pal","*.map"},QDir::Files,QDirIterator::Subdirectories);
            while (iter.hasNext()) copy(iter.next().mid(game.size()+1));
        }
        copy("text/zh-cn/localization.mk");
        for (QString region:{"jp","us","eu","de","zh-cn"}) QVERIFY(QDir().mkpath(tmp.filePath("text/"+region+"/script")));
        copy("src/field_item_records.c");
        if (QFileInfo::exists(game+"/tools/mapcompiler/mapcompiler.cpp")) copy("tools/mapcompiler/mapcompiler.cpp");
        copy("include/field_item_records.h");
        copy("include/map_terrain.hh");
        {
            const auto initial=FieldTable::read(tmp.path());
            QVERIFY(initial.valid);
            auto trial=initial;
            QString slot;
            const QSize bounds(1400,1000);
            const QString hill="MAP_MOTHERS_HILL_MIDDLE";
            if (trial.fixedSlots()) {
                QVERIFY(!trial.change(slot,hill,"MOON_DROP",0,{8,8},bounds).isEmpty());
                slot=initial.rows.first().slot;
                QVERIFY(!trial.change(slot,hill,{},0,{},bounds).isEmpty());
                QVERIFY(!trial.change(slot,hill,"MOON_DROP",0,{1399,0},bounds).isEmpty());
                QVERIFY(!trial.changes(initial));
            } else {
                QCOMPARE(trial.change(slot,hill,"MOON_DROP",0,{8,8},bounds),QString());
                QCOMPARE(slot,"FIELD_ITEM_SPRING_SLOT_26");
                trial.save(tmp.path(),initial);
                auto added=FieldTable::read(tmp.path());
                QVERIFY(added.valid);
                QCOMPARE(added.rows.size(),initial.rows.size()+1);
                QCOMPARE(added.rows[26].area.topLeft(),QPoint(8,8));
                QCOMPARE(added.rows[27].slot,initial.rows[26].slot);
                QVERIFY_EXCEPTION_THROWN(trial.save(tmp.path(),initial),std::runtime_error);
                QCOMPARE(trial.change(slot,hill,{},0,{},bounds),QString());
                QCOMPARE(trial.rows[26].map,"MAP_NONE");
                slot.clear();
                QCOMPARE(trial.change(slot,hill,"MOON_DROP",0,{24,8},bounds),QString());
                QCOMPARE(slot,"FIELD_ITEM_SPRING_SLOT_26");
                slot.clear();
                QCOMPARE(trial.change(slot,hill,"MOON_DROP",2,{8,8},bounds),"No compatible save slot");
                QCOMPARE(trial.change(slot,hill,"MOON_DROP",0,{232,136},bounds),"Field items overlap");
                initial.save(tmp.path(),added);
            }
            Editor ui("en");
            ui.show();
            QVERIFY(ui.openProject(tmp.path(),"jp","mothers_hill_middle"));
            auto bindings=ui.findChild<QPushButton*>("locationLayouts");
            QVERIFY(bindings);
            if (bindings->isVisible()) {
                auto change=[&](QString name){
                    QTimer::singleShot(0,&ui,[name]{
                        auto dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                        if (!dlg) return;
                        auto location=dlg->findChild<QComboBox*>("locationToken");
                        if (!location) { dlg->reject(); return; }
                        location->setCurrentText("MAP_FARMHOUSE");
                        if (dlg->findChild<QComboBox*>("layoutChoice2")) {
                            location->setCurrentText("MAP_FARM");
                            if (auto winter=dlg->findChild<QComboBox*>("layoutChoice-1")) {
                                winter->setCurrentText(name);
                                dlg->accept();
                                return;
                            }
                        }
                        dlg->reject();
                    });
                    bindings->click();
                    Project reopened;
                    reopened.open(tmp.path(),"us");
                    QCOMPARE(reopened.layoutForMap("MAP_FARM",true),name);
                    QCOMPARE(reopened.layoutForMap("MAP_FARM"),QString("farm"));
                };
                change("rose_square_winter");
                change("farm_winter");
            }
            ui.findChild<QPushButton*>("inspect")->click();
            auto canvas=ui.findChild<Canvas*>("canvas");
            const int z=canvas->scale();
            QTest::mousePress(canvas,Qt::LeftButton,{},QPoint(234,138)*z);
            dragTo(canvas,QPoint(34,34)*z);
            QTest::mouseRelease(canvas,Qt::LeftButton,{},QPoint(34,34)*z);
            auto save=ui.findChild<QPushButton*>("save");
            QVERIFY(save->isEnabled());
            ui.findChild<QPushButton*>("undo")->click();
            QVERIFY(!save->isEnabled());
            ui.findChild<QPushButton*>("redo")->click();
            save->click();
            QCOMPARE(FieldTable::read(tmp.path()).rows[0].area.topLeft(),QPoint(32,32));
            QTest::mouseClick(canvas,Qt::RightButton,{},QPoint(34,34)*z);
            auto menu=ui.findChild<QMenu*>("fieldMenu");
            QVERIFY(menu && menu->actions().size()==(initial.fixedSlots()?5:4));
            menu->hide();
            if (!initial.fixedSlots()) {
                menu->actions()[1]->trigger();
                save->click();
                QCOMPARE(FieldTable::read(tmp.path()).rows[0].map,"MAP_NONE");
            } else {
                QCOMPARE(menu->actions()[2]->isEnabled(),initial.supportsEmpty);
                QTimer::singleShot(0,[]{
                    auto dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if (!dlg) return;
                    auto list=dlg->findChild<QTreeWidget*>("slotList");
                    if (list && list->topLevelItemCount()==26 && !list->currentItem()) dlg->accept();
                    else dlg->reject();
                });
                menu->actions()[0]->trigger();
                QVERIFY(!save->isEnabled());
            }
            const bool fixed=initial.fixedSlots();
            QTimer::singleShot(0,[fixed]{
                if (auto dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                    auto boxes=dlg->findChildren<QComboBox*>();
                    auto box=fixed?dlg->findChild<QComboBox*>("slotKind"):boxes[1];
                    if (!box) { dlg->reject(); return; }
                    box->setCurrentIndex(box->findData(fixed?"BLUE_GRASS":"MOON_DROP"));
                    dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                    if (dlg->isVisible()) dlg->reject();
                }
            });
            menu->actions()[fixed?1:0]->trigger();
            save->click();
            QCOMPARE(FieldTable::read(tmp.path()).rows[0].map,hill);
            if (fixed) {
                const auto edited=FieldTable::read(tmp.path());
                QCOMPARE(edited.rows.first().kind,"BLUE_GRASS");
                QCOMPARE(edited.rows.first().slot,initial.rows.first().slot);
                QCOMPARE(edited.changes(initial),1);
                QCOMPARE(edited.header,initial.header);
                QCOMPARE(edited.source,initial.source);
            }
        }
        Project p;
        p.open(tmp.path(),"jp");
        p.load("farm");
        auto original=p.map;
        QVERIFY_EXCEPTION_THROWN(p.duplicateLayout("../invalid"),std::runtime_error);
        p.duplicateLayout("garden");
        QCOMPARE(p.names.last(),QString("garden"));
        QCOMPARE(p.map.grid,original.grid);
        QVERIFY(p.map.terrain!=original.terrain);
        for (int i=0;i<3;++i) {
            QCOMPARE(p.map.cells[i],original.cells[i]);
            QVERIFY(p.map.layers[i]!=original.layers[i]);
        }
        p.map.cells[0][0]^=1024;
        p.save(0);
        p.load("farm");
        QCOMPARE(p.map.cells[0],original.cells[0]);
        QVERIFY_EXCEPTION_THROWN(p.removeLayout(),std::runtime_error);
        p.load("garden");
        p.extendLayout(130,90);
        QVERIFY(p.extensionTarget(false).isEmpty());
        QCOMPARE(p.map.width,130);
        QCOMPARE(p.map.height,90);
        const auto gardenFile=p.mapSources.layoutPaths.value("garden");
        p.removeLayout();
        QVERIFY(!p.names.contains("garden"));
        QVERIFY(QFile::exists(tmp.filePath(gardenFile)));
        for (QString path:units+QStringList{"src/map_data.cc","src/map_terrain.cc","include/map_selection.h","graphics_file_rules.mk"}) {
            QFile src(game+'/'+path),dst(tmp.filePath(path));
            QVERIFY(src.open(QIODevice::ReadOnly) && dst.open(QIODevice::ReadOnly));
            QCOMPARE(src.readAll(),dst.readAll());
        }
        p.load("farm");
        QVERIFY_EXCEPTION_THROWN(p.extendLayout(130,90),std::runtime_error);
        p.load("north_side_town");
        QVERIFY_EXCEPTION_THROWN(p.extendLayout(178,88),std::runtime_error);
        p.load("forest");
        const auto before=p.map;
        QVERIFY_EXCEPTION_THROWN(p.extendLayout(126,66),std::runtime_error);
        p.extendLayout(132,66);
        for (int y=0;y<before.height;++y) {
            QCOMPARE(p.map.grid.mid(y*132,128),before.grid.mid(y*128,128));
            for (int z=0;z<3;++z) QCOMPARE(p.map.cells[z].mid(y*132,128),before.cells[z].mid(y*128,128));
        }
        QCOMPARE(p.map.cells[0].last(),quint16(1023));
        QVERIFY(p.map.attributes.at(p.map.grid.last()).blocked);
        p.load("forest_winter");
        QCOMPARE(p.map.width,132);
        QCOMPARE(p.map.height,66);
        p.load("barn_upgrade_1");
        p.extendLayout(80,38,false);
        for (QString code:{"jp","us","eu","de"}) {
            Project check;
            check.open(tmp.path(),code);
            check.load("barn_upgrade_1");
            QCOMPARE(check.map.grid.size(),80*38);
            QVERIFY(!check.map.attributes.at(check.map.grid.last()).blocked);
        }
        p.load("horse_stable");
        p.open(tmp.path(),"us","zh-cn");
        p.load("horse_stable");
        auto dialog=p.newEvent("Greetings",{});
        QCOMPARE(p.localization,QString("zh-cn"));
        QVERIFY(p.textPath(dialog).contains("/text/zh-cn/script/"));
        QVERIFY(p.scripts().contains(dialog));
        QVERIFY(p.scriptPath(dialog).endsWith(dialog+".script.c"));
        QVERIFY(p.textPath(dialog).endsWith(dialog+".h"));
        QVERIFY(readFile(p.scriptPath(dialog)).contains("ShowTalkMessage(gText_1329_Greetings)"));
        QVERIFY(readFile(p.textPath(dialog)).startsWith("const char gText_1329_Greetings[]"));
        for (QString region:{"jp","us","eu","de"}) QVERIFY(QFile::exists(tmp.filePath("text/"+region+"/script/"+dialog+".h")));
        auto cell=p.map.grid[0];
        Terrain attr=p.map.attributes[cell];
        attr.interact=dialog;
        auto id=p.eventIndex(attr);
        QVERIFY(id>=0);
        p.map.grid[0]=id;
        p.save(-1);
        QVERIFY_EXCEPTION_THROWN(p.removeEvent(dialog),std::runtime_error);
        p.map.grid[0]=cell;
        p.save(-1);
        const QString fixture=qEnvironmentVariable("FOMTMAP_BUNDLE_FIXTURE");
        auto exportFiles=[&]{
            if (fixture.isEmpty()) return;
            QVERIFY(QDir().mkpath(fixture+"/include"));
            QVERIFY(QFile::copy(tmp.filePath("include/fomt_scripts.h"),fixture+"/include/fomt_scripts.h"));
            for (auto dir:{"data/scripts","text"}) {
                QDirIterator it(tmp.filePath(dir),QDir::Files,QDirIterator::Subdirectories);
                while (it.hasNext()) {
                    const auto file=it.next();
                    auto dest=fixture+'/'+QDir(tmp.path()).relativeFilePath(file);
                    QVERIFY(QDir().mkpath(QFileInfo(dest).absolutePath()));
                    QVERIFY(QFile::copy(file,dest));
                }
            }
        };
        p.removeEvent(dialog);
        QVERIFY(!p.scripts().contains(dialog));
        QVERIFY(QFile::exists(tmp.filePath("data/scripts/"+dialog+".script.c.disabled")));
        Editor editor;
        editor.show();
        QVERIFY(editor.openProject(tmp.path(),"jp","horse_stable"));
        QTimer::singleShot(40,&editor,[]{
            auto dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dlg);
            auto apply=dlg->findChild<QPushButton*>("applyExtension");
            QVERIFY(apply && !apply->isEnabled());
            QVERIFY(dlg->findChild<QLabel*>("expansionBackup")->text().contains("Git"));
            dlg->findChild<QSpinBox*>("newWidth")->setValue(38);
            dlg->findChild<QSpinBox*>("newHeight")->setValue(32);
            auto shots=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            QCoreApplication::processEvents();
            if (!shots.isEmpty()) dlg->grab().save(shots+"/extend.png");
            QVERIFY(apply->isEnabled());
            apply->click();
        });
        editor.findChild<QPushButton*>("extendLayout")->click();
        QCOMPARE(editor.findChild<Canvas*>("canvas")->width(),38*8*editor.findChild<Canvas*>("canvas")->scale());
        if (!QStandardPaths::findExecutable("git").isEmpty()) {
            auto git=[&](QStringList args){
                QProcess process;
                process.setWorkingDirectory(tmp.path());
                auto env=QProcessEnvironment::systemEnvironment();
                for (const auto &key:env.keys()) if (key.startsWith("GIT_")) env.remove(key);
                process.setProcessEnvironment(env);
                process.start(QStandardPaths::findExecutable("git"),args);
                if (!process.waitForFinished() || process.exitCode())
                    throw std::runtime_error(process.readAllStandardError().constData());
                return process.readAllStandardOutput();
            };
            git({"init","-q","-b","resize-tests"});
            p.open(tmp.path(),"jp");
            p.load("forest");
            QVERIFY(p.hasExtensionGit());
            const auto path=p.map.layers.at(0);
            const auto file=tmp.filePath(path);
            auto read=[&]{
                QFile input(file);
                if (!input.open(QIODevice::ReadOnly)) throw std::runtime_error("fixture");
                return input.readAll();
            };
            git({"add","--",path});
            auto index=git({"ls-files","--stage"});
            auto branch=git({"symbolic-ref","HEAD"});
            p.map.cells[0][0]^=1024;
            p.save(0);
            const auto original=read();
            p.extendLayout(134,68,true,true);
            const auto expanded=read();
            p.open(tmp.path(),"us");
            p.load("forest_winter");
            QCOMPARE(p.extensionTarget(false),QSize(132,66));
            QFile changed(file);
            QVERIFY(changed.open(QIODevice::WriteOnly|QIODevice::Append));
            changed.write("changed");
            changed.close();
            QVERIFY_EXCEPTION_THROWN(p.restoreExtension(false),std::runtime_error);
            QCOMPARE(read(),expanded+"changed");
            QVERIFY(changed.resize(expanded.size()));
            git({"symbolic-ref","HEAD","refs/heads/other"});
            QVERIFY_EXCEPTION_THROWN(p.restoreExtension(false),std::runtime_error);
            QCOMPARE(read(),expanded);
            git({"symbolic-ref","HEAD","refs/heads/resize-tests"});
            p.restoreExtension(false);
            QCOMPARE(read(),original);
            QCOMPARE(p.extensionTarget(true),QSize(134,68));
            p.restoreExtension(true);
            QCOMPARE(read(),expanded);
            QCOMPARE(git({"ls-files","--stage"}),index);
            QCOMPARE(git({"symbolic-ref","HEAD"}),branch);
            QVERIFY(editor.openProject(tmp.path(),"jp","forest"));
            QTimer::singleShot(40,&editor,[]{
                auto dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                QVERIFY(dlg);
                dlg->findChild<QSpinBox*>("newWidth")->setValue(136);
                QCoreApplication::processEvents();
                const auto shots=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
                if (!shots.isEmpty()) dlg->grab().save(shots+"/with-git.png");
                dlg->reject();
            });
            editor.findChild<QPushButton*>("extendLayout")->click();
            auto menu=editor.menuBar()->findChild<QMenu*>("mapMenu");
            emit menu->aboutToShow();
            auto undo=menu->findChild<QAction*>("undoExpansion");
            QVERIFY(undo && undo->isEnabled());
            QTimer::singleShot(20,&editor,[]{
                auto box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                QVERIFY(box);
                box->button(QMessageBox::Yes)->click();
            });
            undo->trigger();
            QCOMPARE(read(),original);
            QVERIFY(editor.openProject(tmp.path(),"jp","horse_stable"));
        }
        QTimer::singleShot(40,&editor,[]{
            auto dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dlg);
            auto close=qScopeGuard([dlg]{dlg->reject();});
            dlg->findChild<QLineEdit*>("eventName")->setText("GardenGate");
            dlg->findChild<QComboBox*>("eventTemplate")->setCurrentIndex(1);
            dlg->findChild<QComboBox*>("warpTarget")->setCurrentText("MAP_FARM");
            dlg->findChild<QCheckBox*>("warpDoor")->setChecked(true);
            dlg->findChild<QCheckBox*>("warpHorse")->setChecked(true);
            auto pic=dlg->findChild<QLabel*>("warpMap");
            QTest::qWait(100);
            QVERIFY(pic->visibleRegion().contains(pic->rect().center()));
            QTest::mouseClick(pic,Qt::LeftButton,{},pic->rect().center());
            auto code=dlg->findChild<QPlainTextEdit*>("eventPreview")->toPlainText();
            QVERIFY(code.contains("ChangeMap(MAP_FARM, X("));
            QVERIFY(code.contains("PlaySoundSequence(AUDIO_START, AUDIO_SFX_OPEN_DOOR)"));
            QVERIFY(code.contains("SetEntityPosition(ENTITY_FARM_HORSE,"));
            const auto dir=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            if (!dir.isEmpty()) QVERIFY(dlg->grab().save(dir+"/warp.png"));
            close.dismiss();
            dlg->accept();
        });
        editor.findChild<QPushButton*>("newEvent")->click();
        p.open(tmp.path(),"us");
        QCOMPARE(p.destinations.value("EventScript_1330_GardenGate"),QStringList{"farm"});
        p.load("farm");
        auto notice=p.newEvent("VillageNotice",{});
        const auto path=p.scriptPath(notice);
        auto code=readFile(path);
        code.replace("CloseTalkWindow();","CloseTalkWindow();\n    JumpToScript(EventScript_1330_GardenGate);");
        QFile modified(path);
        QVERIFY(modified.open(QIODevice::WriteOnly));
        QCOMPARE(modified.write(code),code.size());
        modified.close();
        p.open(tmp.path(),"us");
        QCOMPARE(p.eventMaps.value(notice),QStringList{"farm"});
        exportFiles();
    }

    void extensionWorkflow()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        const QString game=qEnvironmentVariable("FOMT_SOURCE");
        auto put=[&](const QString &path,const QByteArray &data){
            const auto target=tmp.filePath(path);
            QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()));
            QFile file(target);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(data),data.size());
        };
        auto copy=[&](const QString &path){
            const auto data=readFile(game+'/'+path);
            QVERIFY(!data.isEmpty());
            put(path,data);
        };
        for (const auto &path:graphicsUnits(game)) copy(path);
        copy("include/constants/maps.h");
        const bool merged=QFileInfo::exists(game+"/data/npcs/mary/schedule.json");
        const bool json=merged || QFileInfo::exists(game+"/data/npcs/mary/paths.json");
        const QString schedule=merged?"data/npcs/mary/schedule.json":json?"data/npcs/mary/paths.json":"src/npc_schedule_mary.cc";
        copy(schedule);
        const QString header=merged?schedule:json?"data/npcs/mary/schedules.json":"include/npc_schedule_mary.hh";
        if (!merged) copy(header);
        const auto headerBytes=readFile(tmp.filePath(header));
        const auto scheduleBytes=readFile(tmp.filePath(schedule));
        ScheduleRoute speedRoute;
        if (json) {
            auto readNpc=[&]{return NpcSchedule::read(tmp.path(),"jp",{"jp","us"}).value("mary");};
            const auto npc=readNpc();
            speedRoute=npc.paths.at(0).route;
            auto stationary=npc.paths.at(17).route;
            QVERIFY(stationary.insert(0,{111,99}));
            put(header,headerBytes+"\n");
            QVERIFY(!stationary.save());
            put(header,headerBytes);
            QVERIFY(stationary.save());
            auto active=readNpc().paths.at(17).route;
            QVERIFY(active.remove(1));
            QVERIFY(active.save());
            QCOMPARE(readFile(tmp.filePath(schedule)),scheduleBytes);
            speedRoute.move(1,{97,95});
            QVERIFY(speedRoute.revised().contains("\"coordinate\": 97"));
        } else {
            const auto digest=QCryptographicHash::hash(scheduleBytes,QCryptographicHash::Sha256);
            QVERIFY(speedRoute.load(tmp.filePath(schedule),0,digest,QPolygon() << QPoint(176,120) << QPoint(72,120) << QPoint(176,120)));
            speedRoute.move(1,{97,95});
            QCOMPARE(speedRoute.path().at(1),QPoint(97,120));
            QVERIFY(speedRoute.revised().contains("{ 97, 2, 120, 2, false }"));
            QVERIFY(speedRoute.insert(1,{97,160}));
            QVERIFY(speedRoute.revised().contains("{ 160, 2, 0, 0, true }"));
            QVERIFY(speedRoute.revisedHeader().contains("PathPointB points_0[3];"));
            QVERIFY(speedRoute.remove(2));
            QCOMPARE(speedRoute.revisedHeader(),headerBytes);
            QVERIFY(!speedRoute.references.isEmpty());
            ScheduleRoute stationary;
            QVERIFY(stationary.load(tmp.filePath(schedule),17,digest,QPolygon() << QPoint(228,145)));
            stationary.move(0,{77,99});
            QVERIFY(stationary.revised().contains("{ nullptr, 0, 77, 99, 2, 1, false }"));
            QVERIFY(stationary.insert(0,{111,99}));
            QVERIFY(stationary.revisedHeader().contains("PathPointA points_17[1];"));
            QVERIFY(stationary.revised().contains("gMaryScheduleData.points_17, ARRAY_COUNT(gMaryScheduleData.points_17)"));
            put(header,headerBytes+"\n");
            QVERIFY(!stationary.save());
            QCOMPARE(readFile(tmp.filePath(schedule)),scheduleBytes);
            put(header,headerBytes);
            QVERIFY(stationary.save());
            ScheduleRoute reloaded;
            const auto newDigest=QCryptographicHash::hash(readFile(tmp.filePath(schedule)),QCryptographicHash::Sha256);
            QVERIFY(reloaded.load(tmp.filePath(schedule),17,newDigest,QPolygon() << QPoint(77,99) << QPoint(111,99)));
            put(schedule,scheduleBytes);
            put(header,headerBytes);
        }
        const QByteArray farm="#include \"data/maps/farm/layout.inc\"\n";
        const QByteArray custom="#include \"data/maps/custom/layout.inc\"\n";
        put("src/map_data.cc",farm);
        put("src/map_terrain.cc","#include \"data/maps/farm/terrain.inc\"\n");
        if (QFileInfo::exists(game+"/data/maps/farm/layout.inc")) copy("data/maps/farm/layout.inc");
        else {
            Project source;
            source.open(game,"jp");
            put("data/maps/farm/layout.inc",source.mapSources.fields(source.root,"farm").join(", ").toLatin1()+", 0, 0, 0");
        }
        if (QFileInfo::exists(game+"/data/maps/farm/terrain.inc")) copy("data/maps/farm/terrain.inc");
        else {
            Project source;
            source.open(game,"jp");
            source.load("farm");
            put("data/maps/farm/terrain.inc",legacyTerrain(source));
        }
        Project reference;
        reference.open(game,"jp");
        reference.load("farm");
        copy(reference.map.tiles);
        for (const auto &path:reference.map.palettes+reference.map.layers) copy(path);
        put("data/scripts/fomt_scripts.mary.h","mary_script_table {\n NULL,\n Start,\n};");
        put("data/scripts/another_file.mary.c","void Start(void) {\n}\n");
        Editor editor("en");
        editor.setAttribute(Qt::WA_DontShowOnScreen);
        editor.show();
        QVERIFY(editor.openProject(tmp.path()));
        auto list=editor.findChild<QTreeWidget*>("layouts");
        auto scripts=editor.findChild<QComboBox*>("scripts");
        auto reload=editor.findChild<QPushButton*>("reload");
        auto viewer=editor.findChild<QPlainTextEdit*>("source");
        auto show=editor.findChild<QPushButton*>("viewScript");
        auto canvas=editor.findChild<Canvas*>("canvas");
        QCOMPARE(list->topLevelItemCount(),1);
        QCOMPARE(scripts->count(),1);
        auto respond=[](QMessageBox::StandardButton key) {
            QTimer::singleShot(0,qApp,[key]{
                auto dlg=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                QVERIFY(dlg);
                dlg->button(key)->click();
            });
        };
        auto routes=editor.findChild<QTreeWidget*>("routes");
        auto matches=routes->findItems("mary  #16",Qt::MatchContains);
        QVERIFY(!matches.isEmpty());
        routes->setCurrentItem(matches.first());
        editor.findChild<QPushButton*>("editRoute")->click();
        {
            QTest::qWait(100);
            auto dialog=editor.findChild<QWidget*>("routeEditorPage");
            QVERIFY(dialog && dialog->isVisible() && dialog->window()==&editor);
            QVERIFY(!QApplication::activeModalWidget());
            auto map=dialog->findChild<QGraphicsView*>("routeMap");
            auto code=dialog->findChild<QPlainTextEdit*>("routeCode");
            QVERIFY(map && code);
            auto points=dialog->findChild<QListWidget*>("routePoints");
            auto undoRoute=dialog->findChild<QPushButton*>("routeUndo");
            auto canvas=map->viewport();
            auto tail=map->mapFromScene(QPointF(228,145));
            auto corner=map->mapFromScene(QPointF(228,195));
            auto finish=map->mapFromScene(QPointF(300,195));
            QTest::mousePress(canvas,Qt::LeftButton,{},tail);
            for (int offset=1;offset<=30;++offset)
                dragTo(canvas,map->mapFromScene(QPointF(228+offset,145+offset)));
            QTest::keyClick(map,Qt::Key_Escape);
            QTest::mouseRelease(canvas,Qt::LeftButton,{},map->mapFromScene(QPointF(258,175)));
            QCOMPARE(points->count(),3);
            QTest::mousePress(canvas,Qt::LeftButton,{},tail);
            dragTo(canvas,map->mapFromScene(QPointF(229,177)));
            dragTo(canvas,corner);
            dragTo(canvas,finish);
            const auto directory=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            if (!directory.isEmpty()) QVERIFY(editor.grab().save(directory+"/stroke.png"));
            QTest::mouseRelease(canvas,Qt::LeftButton,{},finish);
            QCOMPARE(points->count(),5);
            QVERIFY((code->toPlainText().contains("{ 11, 195, true }") || code->toPlainText().contains("\"axis\": \"y\", \"coordinate\": 195, \"instant\": 11")));
            QVERIFY((code->toPlainText().contains("{ 12, 300, false }") || code->toPlainText().contains("\"axis\": \"x\", \"coordinate\": 300, \"instant\": 12")));
            undoRoute->click();
            QCOMPARE(points->count(),3);
            auto menuClick=[&](QPoint pixel,const QString &actionName){
                QTimer::singleShot(50,dialog,[actionName]{
                    auto menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                    QVERIFY(menu);
                    auto action=menu->findChild<QAction*>(actionName);
                    if (!action || !action->isEnabled()) { menu->close(); QFAIL("Missing menu action"); }
                    QTest::mouseClick(menu,Qt::LeftButton,{},menu->actionGeometry(action).center());
                });
                QTest::mouseClick(canvas,Qt::RightButton,{},pixel);
            };
            auto middle=map->mapFromScene(QPointF(282,145));
            menuClick(middle,"insertHere");
            QCOMPARE(points->count(),4);
            menuClick(middle,"deleteHere");
            QCOMPARE(points->count(),3);
            dialog->findChild<QPushButton*>("movePoints")->click();
            auto start=map->mapFromScene(QPointF(340,145));
            auto end=map->mapFromScene(QPointF(365,165));
            QTest::mousePress(map->viewport(),Qt::LeftButton,{},start);
            dragTo(map->viewport(),end);
            QVERIFY((code->toPlainText().contains("{ 6, 165, true }") || code->toPlainText().contains("\"axis\": \"y\", \"coordinate\": 165, \"instant\": 6")));
            QTest::mouseRelease(map->viewport(),Qt::LeftButton,{},end);
            QCOMPARE(dialog->findChild<QSpinBox*>("routeX")->value(),340);
            QCOMPARE(readFile(tmp.filePath(schedule)),scheduleBytes);
            dialog->findChild<QPushButton*>("routeUndo")->click();
            QVERIFY((code->toPlainText().contains("{ 6, 145, true }") || code->toPlainText().contains("\"axis\": \"y\", \"coordinate\": 145, \"instant\": 6")));
            dialog->findChild<QPushButton*>("routeRedo")->click();
            QVERIFY((code->toPlainText().contains("{ 6, 165, true }") || code->toPlainText().contains("\"axis\": \"y\", \"coordinate\": 165, \"instant\": 6")));
            auto add=dialog->findChild<QPushButton*>("addX");
            QVERIFY(add->isEnabled());
            QTest::mouseDClick(map->viewport(),Qt::LeftButton,{},map->mapFromScene(QPointF(304,165)));
            QVERIFY((code->toPlainText().contains("{ 8, 304, false }") || code->toPlainText().contains("\"axis\": \"x\", \"coordinate\": 304, \"instant\": 8")));
            dialog->findChild<QPushButton*>("routeUndo")->click();
            add->click();
            QVERIFY(code->toPlainText().contains(json?"\"2\": {":"points_16[3]"));
            QVERIFY((code->toPlainText().contains("{ 8, 356, false }") || code->toPlainText().contains("\"axis\": \"x\", \"coordinate\": 356, \"instant\": 8")));
            dialog->findChild<QPushButton*>("deletePoint")->click();
            QVERIFY(!code->toPlainText().contains(json?"\"2\": {":"points_16[3]"));
            dialog->findChild<QPushButton*>("routeUndo")->click();
            QVERIFY(code->toPlainText().contains(json?"\"2\": {":"points_16[3]"));
            QCOMPARE(readFile(tmp.filePath(header)),headerBytes);
            dialog->findChild<QPushButton*>("playRoute")->click();
            QTest::qWait(150);
            const auto dir=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/route.png"));
            respond(QMessageBox::Save);
            dialog->findChild<QPushButton*>("saveRoute")->click();
        }
        auto expectedBytes=scheduleBytes;
        if (json) {
            auto motion=NpcSchedule::read(tmp.path(),"jp",{"jp","us"}).value("mary").paths.at(16).route;
            QCOMPARE(motion.path().size(),4);
            QCOMPARE(motion.path().at(2),QPoint(356,165));
            QCOMPARE(motion.parameter(2),8);
            if (!merged) QCOMPARE(readFile(tmp.filePath(header)),headerBytes);
            expectedBytes=motion.revised();
        } else {
            const int pointOffset=expectedBytes.indexOf("{ 6, 145, true }",expectedBytes.indexOf("// points_16"));
            QVERIFY(pointOffset>0);
            expectedBytes.replace(pointOffset+5,3,"165");
            const int nextPoint=expectedBytes.indexOf("        { 10, 228, false }",pointOffset);
            QVERIFY(nextPoint>0);
            expectedBytes.insert(nextPoint,scheduleBytes.contains("\r\n")?"        { 8, 356, false },\r\n":"        { 8, 356, false },\n");
            auto expectedHeader=headerBytes;
            expectedHeader.replace("points_16[2]","points_16[3]");
            QCOMPARE(readFile(tmp.filePath(header)),expectedHeader);
        }
        QCOMPARE(readFile(tmp.filePath(schedule)),expectedBytes);
        QVERIFY(!speedRoute.save());
        QCOMPARE(readFile(tmp.filePath(schedule)),expectedBytes);
        QCOMPARE(routes->currentItem()->data(0,Qt::UserRole).value<QPolygon>().last(),QPoint(228,165));
        QCOMPARE(routes->currentItem()->data(0,Qt::UserRole).value<QPolygon>().at(2),QPoint(356,165));
        put("data/maps/custom/layout.inc",readFile(tmp.filePath("data/maps/farm/layout.inc")));
        put("src/map_data.cc","// #include \"data/maps/removed/layout.inc\"\n"+custom+farm);
        put("data/scripts/another_file.mary.c","void Start(void) {\n CallScript(VisitOrchard);\n}\n");
        put("data/scripts/fruit.mary.c","#include \"fruit.mary.h\"\nvoid VisitOrchard(void) {\n}\n");
        put("text/jp/script/fruit.mary.h","mary_text_table { const char fruit[] = \"fruit\"; }");
        put("data/scripts/fomt_scripts.mary.h","mary_script_table {\n NULL,\n Start,\n VisitOrchard,\n};");
        reload->click();
        QCOMPARE(list->topLevelItemCount(),2);
        QCOMPARE(list->currentItem()->data(1,Qt::UserRole).toString(),QString("farm"));
        QCOMPARE(scripts->count(),2);
        scripts->setCurrentText("Start");
        show->click();
        QVERIFY(viewer->toPlainText().contains("CallScript(VisitOrchard)"));
        auto save=editor.findChild<QPushButton*>("save");
        auto src=editor.findChild<SourceEdit*>("source");
        const auto initial=src->toPlainText();
        const auto size=src->font().pointSizeF();
        auto wrap=editor.findChild<QCheckBox*>("wrap");
        QVERIFY(wrap->isChecked());
        QTest::keyClick(src,Qt::Key_Plus,Qt::ControlModifier);
        QVERIFY(src->font().pointSizeF()>size);
        QTest::keyClick(src,Qt::Key_0,Qt::ControlModifier);
        QCOMPARE(src->font().pointSizeF(),size);
        wrap->click();
        QCOMPARE(src->lineWrapMode(),QPlainTextEdit::NoWrap);
        wrap->click();
        QCOMPARE(src->toPlainText(),initial);
        QVERIFY(!save->isEnabled());
        QVERIFY(src->search("VisitOrchard"));
        QCOMPARE(src->textCursor().blockNumber(),1);
        src->goToLine(2);
        src->insertPlainText(" CallScript(VisitOrchard);\n");
        QVERIFY(save->isEnabled());
        src->undo();
        QCOMPARE(src->toPlainText(),initial);
        src->redo();
        QCoreApplication::processEvents();
        QVERIFY(!src->document()->firstBlock().layout()->formats().isEmpty());
        save->click();
        QCOMPARE(readFile(tmp.filePath("data/scripts/another_file.mary.c")).count("CallScript"),2);
        QVERIFY(!save->isEnabled());
        scripts->setCurrentText("VisitOrchard");
        show->click();
        QVERIFY(viewer->toPlainText().contains("void VisitOrchard"));
        editor.findChild<SourceEdit*>("regional")->setFocus();
        src=editor.findChild<SourceEdit*>("regional");
        QVERIFY(src->toPlainText().contains("mary_text_table"));
        src->moveCursor(QTextCursor::End);
        src->insertPlainText(" // {Press}\\r\\n");
        auto region=editor.findChild<QComboBox*>("region");
        const QByteArray us="mary_text_table {\n const char other[] = \"A\";\n const char fruit[] = \"US\"; }";
        put("text/us/script/fruit.mary.h",us);
        put("text/eu/script/fruit.mary.h","mary_text_table { const char other[] = \"EU\"; }");
        respond(QMessageBox::Cancel);
        region->setCurrentText("US");
        QCOMPARE(region->currentText(),QString("JP"));
        QVERIFY(src->modified());
        QVERIFY(!readFile(tmp.filePath("text/jp/script/fruit.mary.h")).contains("Press"));
        respond(QMessageBox::Save);
        region->setCurrentText("US");
        QCOMPARE(region->currentText(),QString("US"));
        QCOMPARE(src->textCursor().blockNumber(),2);
        QCOMPARE(readFile(tmp.filePath("text/us/script/fruit.mary.h")),us);
        QVERIFY(readFile(tmp.filePath("text/jp/script/fruit.mary.h")).endsWith("{Press}\\r\\n"));
        QVERIFY(!save->isEnabled());
        src->insertPlainText("unsaved");
        respond(QMessageBox::Discard);
        region->setCurrentText("EU");
        QCOMPARE(readFile(tmp.filePath("text/us/script/fruit.mary.h")),us);
        QVERIFY(editor.statusBar()->currentMessage().contains("fruit"));
        region->setCurrentText("DE");
        QVERIFY(src->isReadOnly());
        QVERIFY(src->toPlainText().contains("No source"));
        region->setCurrentText("US");
        QCOMPARE(src->textCursor().blockNumber(),2);
        QVERIFY(!src->isReadOnly());
        put("text/fr-test/localization.mk","LANGUAGE_CODE := EU\n");
        put("text/fr-test/script/fruit.mary.h","const char fruit[] = \"Pomme\";");
        put("text/invalid/script/fruit.mary.h","ignored");
        reload->click();
        auto localization=editor.findChild<QComboBox*>("localization");
        QVERIFY(localization->findData("fr-test")>=0);
        QCOMPARE(localization->findData("invalid"),-1);
        localization->setCurrentIndex(localization->findData("fr-test"));
        QVERIFY(src->toPlainText().contains("Pomme"));
        QCOMPARE(region->currentText(),QString("US"));
        src->moveCursor(QTextCursor::End);
        src->insertPlainText(" // modified");
        respond(QMessageBox::Cancel);
        localization->setCurrentIndex(0);
        QCOMPARE(localization->currentData().toString(),QString("fr-test"));
        QVERIFY(src->modified());
        respond(QMessageBox::Save);
        localization->setCurrentIndex(0);
        QCOMPARE(readFile(tmp.filePath("text/us/script/fruit.mary.h")),us);
        QVERIFY(readFile(tmp.filePath("text/fr-test/script/fruit.mary.h")).endsWith("// modified"));
        QVERIFY(src->toPlainText().contains("US"));
        region->setCurrentText("JP");
        list->setCurrentItem(list->topLevelItem(0));
        editor.findChild<QPushButton*>("erase")->click();
        QTest::mouseClick(canvas,Qt::LeftButton,{},QPoint(5,5));
        QVERIFY(save->isEnabled());
        respond(QMessageBox::Cancel);
        reload->click();
        QVERIFY(save->isEnabled());
        respond(QMessageBox::Save);
        save->click();
        QVERIFY(!save->isEnabled());
        const auto bytes=readFile(tmp.filePath(reference.map.layers.first()));
        QCOMPARE(bytes.left(2),QByteArray::fromHex("ff03"));
        auto layer=editor.findChild<QButtonGroup*>("layer");
        layer->button(3)->click();
        auto terrain=editor.findChild<QComboBox*>("terrain");
        terrain->setCurrentIndex(5);
        editor.findChild<QPushButton*>("paint")->click();
        QTest::mouseClick(canvas,Qt::LeftButton,{},QPoint(5,5));
        QVERIFY(save->isEnabled());
        respond(QMessageBox::Save);
        save->click();
        QVERIFY(!save->isEnabled());
        editor.findChild<QPushButton*>("inspect")->click();
        QTest::mouseClick(canvas,Qt::LeftButton,{},QPoint(20,5));
        QTimer::singleShot(0,[]{
            auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto boxes=dialog->findChildren<QComboBox*>();
            QCOMPARE(boxes.size(),2);
            boxes.last()->setCurrentText("Start");
            dialog->accept();
        });
        editor.findChild<QPushButton*>("setEvent")->click();
        QVERIFY(save->isEnabled());
        editor.findChild<QPushButton*>("undo")->click();
        QVERIFY(!save->isEnabled());
        editor.findChild<QPushButton*>("redo")->click();
        respond(QMessageBox::Save);
        save->click();
        QVERIFY(!save->isEnabled());
        auto allEvents=editor.findChild<QTreeWidget*>("allEvents");
        allEvents->setCurrentItem(allEvents->findItems("Start",Qt::MatchExactly).first());
        respond(QMessageBox::Yes);
        editor.findChild<QPushButton*>("unbindEvent")->click();
        QVERIFY(save->isEnabled());
        editor.findChild<QPushButton*>("undo")->click();
        QVERIFY(!save->isEnabled());
        put("src/map_data.cc",farm);
        QVERIFY(QFile::remove(tmp.filePath("data/scripts/fruit.mary.c")));
        reload->click();
        QCOMPARE(list->topLevelItemCount(),1);
        QCOMPARE(scripts->count(),1);
        QCOMPARE(list->currentItem()->data(1,Qt::UserRole).toString(),QString("farm"));
        Project verify;
        verify.open(tmp.path(),"jp");
        verify.load("farm");
        QCOMPARE(verify.map.grid.at(0),5);
        QCOMPARE(verify.map.attributes.at(verify.map.grid.at(1)).interact,QString("Start"));
        QVERIFY(verify.warnings.contains("Missing CallScript target: VisitOrchard"));
        QVERIFY(verify.warnings.contains("Table entry without definition: VisitOrchard"));
    }

    void waitPreview()
    {
        QTemporaryDir prefs;
        QVERIFY(prefs.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,prefs.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        Editor editor("zh_CN");
        editor.setAttribute(Qt::WA_DontShowOnScreen);
        editor.show();
        QVERIFY(editor.openProject(qEnvironmentVariable("FOMT_SOURCE"),"jp","mothers_hill_middle"));
        auto routes=editor.findChild<QTreeWidget*>("routes");
        editor.findChild<QTabWidget*>("catalog")->setCurrentIndex(2);
        auto matches=schedule(routes,"mary",7);
        QVERIFY(!matches.isEmpty());
        routes->setCurrentItem(matches.first());
        emit routes->itemClicked(matches.first(),0);
        editor.findChild<QCheckBox*>("showRoutes")->click();
        auto walk=editor.findChild<QPushButton*>("walkMain");
        walk->click();
        auto mainCanvas=editor.findChild<Canvas*>("canvas");
        QTRY_VERIFY_WITH_TIMEOUT(!mainCanvas->visibleActors().last().badge.isEmpty(),2200);
        walk->click();
        auto badge=mainCanvas->visibleActors().last().badge;
        QTest::qWait(110);
        QCOMPARE(mainCanvas->visibleActors().last().badge,badge);
        auto shots=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
        if (!shots.isEmpty()) QVERIFY(editor.grab().save(shots+"/main-wait.png"));
        walk->click();
        editor.findChild<QPushButton*>("editRoute")->click();
        {
            QTest::qWait(100);
            auto dialog=editor.findChild<QWidget*>("routeEditorPage");
            QVERIFY(dialog && dialog->isVisible() && dialog->window()==&editor);
            QVERIFY(!QApplication::activeModalWidget());
            auto delay=dialog->findChild<QSpinBox*>("routeDelay");
            auto map=dialog->findChild<QGraphicsView*>("routeMap");
            QVERIFY(delay && map);
            QCOMPARE(delay->value(),120);
            delay->setValue(150);
            auto pages=editor.findChild<QTabWidget*>("workPages");
            pages->setCurrentIndex(0);
            pages->setCurrentIndex(1);
            QCOMPARE(delay->value(),150);
            QVERIFY(dialog->findChild<QPlainTextEdit*>("routeCode")->toPlainText().contains(QRegularExpression("150, 2, false|waitFrames.?: 150")));
            dialog->findChild<QPushButton*>("routeUndo")->click();
            QCOMPARE(delay->value(),120);
            dialog->findChild<QPushButton*>("playRoute")->click();
            QTRY_VERIFY_WITH_TIMEOUT(map->property("waiting").toBool(),2000);
            QCOMPARE(map->property("walkFacing").toInt(),3);
            QVERIFY(dialog->findChild<QPlainTextEdit*>("routeCode")->textCursor().selectedText().contains(QRegularExpression("392, 2, 120, 3|coordinate.?: 392")));
            auto status=dialog->findChild<QLabel*>("routeStatus");
            auto play=dialog->findChild<QPushButton*>("playRoute");
            QVERIFY(dialog->findChild<QCheckBox*>("loopPlayback")->isChecked());
            play->click();
            const auto first=status->text();
            QTest::qWait(120);
            QCOMPARE(first,status->text());
            play->click();
            QTest::qWait(250);
            QVERIFY(map->property("waiting").toBool());
            QVERIFY(first!=status->text());
            const auto dir=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/delay.png"));
            QTRY_VERIFY_WITH_TIMEOUT(!map->property("waiting").toBool(),2500);
            QCOMPARE(map->property("walkFacing").toInt(),2);
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
        }
    }

    void terrainBrush()
    {
        const auto root=qEnvironmentVariable("FOMT_SOURCE");
        if (!QFileInfo::exists(root+"/data/maps/barn/layouts/upgrade_1/terrain.json"))
            QSKIP("Legacy terrain");
        Editor ui("en");
        QVERIFY(ui.openProject(root,"jp","barn_upgrade_1"));
        ui.show();
        auto canvas=ui.findChild<Canvas*>("canvas");
        auto action=ui.findChild<QComboBox*>("terrainAction");
        auto index=ui.findChild<QComboBox*>("terrain");
        auto scroll=ui.findChild<QScrollArea*>("attributeScroll");
        auto save=ui.findChild<QPushButton*>("save");
        QVERIFY(canvas && action && index && scroll && save);
        const int count=index->count();
        auto cell=[&](Canvas::Tool tool){
            emit canvas->startEdit();
            emit canvas->applyTool({0,0},tool);
            emit canvas->finishEdit();
        };
        cell(Canvas::Inspect);
        const auto id=index->currentIndex();
        QVERIFY(id>=0);
        auto key=scroll->widget()->layout()->itemAt(id)->widget()->findChild<QToolButton*>();
        QVERIFY(key->isChecked());
        key->click();
        QCOMPARE(canvas->isolatedIndex(),id);
        auto brush=[&](int op){
            action->setCurrentIndex(op);
            emit action->activated(op);
            cell(Canvas::Paint);
        };
        brush(3);
        QCOMPARE(index->count(),count+1);
        QVERIFY(save->isEnabled());
        brush(4);
        QCOMPARE(index->currentIndex(),id);
        QCOMPARE(index->count(),count+1);
        auto undo=ui.findChild<QPushButton*>("undo");
        QVERIFY(undo);
        undo->click();
        undo->click();
        QCOMPARE(index->count(),count);
        QVERIFY(!save->isEnabled());
        ui.findChild<QPushButton*>("addAttribute")->click();
        QCOMPARE(index->count(),count+1);
        QVERIFY(save->isEnabled());
        undo->click();
        QVERIFY(!save->isEnabled());
    }
    void dayTracks()
    {
        const QString root=qEnvironmentVariable("FOMT_SOURCE");
        if (!QFileInfo::exists(root+"/data/npcs/may/schedule.json")) QSKIP("Native schedules");
        Editor ui("en");
        QVERIFY(ui.openProject(root,"jp","farm"));
        auto tabs=ui.findChild<QTabBar*>("bottomTabs");
        auto script=ui.findChild<QPlainTextEdit*>("source");
        QVERIFY(tabs && script);
        script->insertPlainText("unsaved");
        const auto original=script->toPlainText();
        tabs->setCurrentIndex(1);
        auto page=ui.findChild<QWidget*>("timelinePage");
        QVERIFY(page);
        QSet<QString> names{page->property("actor").toString()};
        const auto actors=page->findChildren<QComboBox*>("trackActor");
        for (auto box:actors) names.insert(box->currentData().toString());
        QCOMPARE(names.size(),actors.size()+1);
        QVERIFY(names.contains("may"));
        auto strip=page->findChild<QSlider*>("dayStrip");
        QVERIFY(strip);
        strip->setValue(1525);
        tabs->setCurrentIndex(0);
        QCOMPARE(script->toPlainText(),original);
        tabs->setCurrentIndex(1);
        QCOMPARE(strip->value(),1525);
        for (auto box:actors) QCOMPARE(box->parentWidget()->findChild<QSlider*>()->value(),1525);
    }
    void emptyDay()
    {
        const QString root=qEnvironmentVariable("FOMT_SOURCE");
        if (!QFileInfo::exists(root+"/data/npcs/may/schedule.json")) QSKIP("Native schedules");
        Editor ui("en");
        QVERIFY(ui.openProject(root,"jp","tutorial_crop_field"));
        auto tabs=ui.findChild<QTabBar*>("bottomTabs");
        tabs->setCurrentIndex(1);
        auto page=ui.findChild<QWidget*>("timelinePage");
        QVERIFY(page);
        QVERIFY(!page->findChild<QSlider*>("dayStrip"));
        auto add=page->findChild<QPushButton*>();
        QVERIFY(add);
        add->click();
        auto next=ui.findChild<QWidget*>("timelinePage");
        QVERIFY(next && next!=page);
        QCOMPARE(next->property("layoutId").toString(),QString("tutorial_crop_field"));
    }
    void miniMaps()
    {
        const QString root=qEnvironmentVariable("FOMT_SOURCE");
        if (!QFileInfo::exists(root+"/data/maps/town_map.json")) QSKIP("Native mini maps");
        Project p;
        p.open(root,"jp");
        for (bool farm:{true,false}) for (int season=0;season<4;++season) {
            MiniMap m(p,farm,season);
            QCOMPARE(m.render().size(),farm?QSize(512,352):QSize(240,104));
            QVERIFY(m.layers.first().cell({0,0})>=0);
            QCOMPARE(m.layers.first().cell({-1,0}),-1);
        }
    }
    void projectUI()
    {
        QTemporaryDir prefs;
        QVERIFY(prefs.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,prefs.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        Editor editor("zh_CN");
        editor.setAttribute(Qt::WA_DontShowOnScreen);
        editor.resize(1380,880);
        editor.show();
        QVERIFY(editor.openProject(qEnvironmentVariable("FOMT_SOURCE"),"jp","farm"));
        QCoreApplication::processEvents();
        auto canvas = editor.findChild<Canvas*>("canvas");
        auto save = editor.findChild<QPushButton*>("save");
        auto lng = editor.findChild<QComboBox*>("language");
        auto layer = editor.findChild<QButtonGroup*>("layer");
        QVERIFY(canvas && save && lng && layer);
        auto shot = [&](const QString &name) {
            QCoreApplication::processEvents();
            const QString dir = qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+'/'+name+".png"));
        };
        shot("farm");
        auto layouts=editor.findChild<QTreeWidget*>("layouts");
        auto query=editor.findChild<QLineEdit*>("filter");
        auto rose=layouts->topLevelItem(2);
        QCOMPARE(rose->text(1),QString("ローズ広場"));
        QCOMPARE(rose->toolTip(1),QString("rose_square"));
        for (QString term:{"ローズ","rose_square","Rose Square","02"}) {
            query->setText(term);
            QVERIFY(!rose->isHidden());
            QVERIFY(layouts->topLevelItem(0)->isHidden());
        }
        query->clear();
        lng->setCurrentIndex(lng->findData("de"));
        QCOMPARE(rose->text(1),QString("ローズ広場"));
        lng->setCurrentIndex(lng->findData("zh_CN"));
        auto atlas=editor.findChild<Canvas*>("atlas");
        auto regional=editor.findChild<SourceEdit*>("regional");
        QVERIFY(atlas->isVisible() && regional->isVisible());
        QVERIFY(!editor.findChild<SourceEdit*>("source")->toPlainText().isEmpty());
        QVERIFY(editor.findChild<QTreeWidget*>("routes")->topLevelItemCount()>0);
        auto nav=editor.findChild<QTabWidget*>("catalog");
        nav->setCurrentIndex(2);
        auto routes=editor.findChild<QTreeWidget*>("routes");
        QVERIFY(editor.findChild<QCheckBox*>("grid")->isChecked());
        QVERIFY(!routes->topLevelItem(0)->icon(0).isNull());
        QVERIFY(!canvas->visibleActors().isEmpty());
        const auto may=schedule(routes,"may",16);
        QVERIFY(!may.isEmpty());
        routes->setCurrentItem(may.first());
        emit routes->itemClicked(may.first(),0);
        if (may.first()->data(0,Qt::UserRole+8).value<ScheduleRoute>().json()) {
            auto tabs=editor.findChild<QTabWidget*>("scheduleBrowser");
            auto entries=tabs->findChild<QTreeWidget*>("npcEntries");
            auto references=tabs->findChild<QTreeWidget*>("npcReferencesList");
            auto paths=tabs->findChild<QComboBox*>("npcPaths");
            QVERIFY(entries->currentItem());
            emit entries->itemClicked(entries->currentItem(),0);
            QCOMPARE(tabs->currentIndex(),1);
            QCOMPARE(paths->currentIndex(),16);
            QVERIFY(references->topLevelItemCount()>0);
            emit references->itemClicked(references->topLevelItem(0),0);
            QCOMPARE(tabs->currentIndex(),0);
            QCOMPARE(entries->currentItem()->text(2),"#16");
            paths->setCurrentIndex(0);
            QVERIFY(references->topLevelItemCount()>1);
        }
        editor.findChild<QTabWidget*>("workPages")->setCurrentIndex(1);
        {
            QTest::qWait(150);
            auto dialog=editor.findChild<QWidget*>("routeEditorPage");
            QVERIFY(dialog && dialog->isVisible() && dialog->window()==&editor);
            QVERIFY(!QApplication::activeModalWidget());
            auto code=dialog->findChild<QPlainTextEdit*>("routeCode")->toPlainText();
            QVERIFY2(code.contains("\"instant\": 4") || code.contains("entries_5") && code.contains("payload_storage[16]") && code.contains("points_16[2]"),qPrintable(code));
            auto points=dialog->findChild<QListWidget*>("routePoints");
            QVERIFY(points->item(1)->text().contains("07:04"));
            QVERIFY(points->item(2)->text().contains("07:10"));
            const auto dir=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/may.png"));
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
        }
        const auto maryItems=schedule(routes,"mary");
        QVERIFY(!maryItems.isEmpty());
        emit routes->itemClicked(maryItems.first(),0);
        QVERIFY(canvas->visibleActors().size()>1);
        QVERIFY(canvas->visibleActors().last().focused);
        auto npcSource=editor.findChild<SourceEdit*>("source");
        QVERIFY(npcSource->toPlainText().contains("EventScript_1014_"));
        QVERIFY(npcSource->textCursor().block().text().contains("MAP_FARM:"));
        QCOMPARE(npcSource->textCursor().selectedText(),QString("MAP_FARM"));
        editor.findChild<QPushButton*>("editRoute")->click();
        {
            QTest::qWait(200);
            auto dialog=editor.findChild<QWidget*>("routeEditorPage");
            QVERIFY(dialog && dialog->isVisible() && dialog->window()==&editor);
            QVERIFY(!QApplication::activeModalWidget());
            auto code=dialog->findChild<QPlainTextEdit*>("routeCode");
            QVERIFY(code && code->isReadOnly());
            QVERIFY((code->toPlainText().contains("{ 6, 145, true }") || code->toPlainText().contains("\"axis\": \"y\", \"coordinate\": 145, \"instant\": 6")));
            QVERIFY(!dialog->findChild<QPushButton*>("saveRoute")->isEnabled());
            dialog->findChild<QPushButton*>("playRoute")->click();
            QTest::qWait(900);
            auto map=dialog->findChild<QGraphicsView*>("routeMap");
            QVERIFY(map->property("walkFacing").isValid());
            QCOMPARE(map->property("walkFacing").toInt(),0);
            const auto dir=qEnvironmentVariable("FOMTMAP_SCREENSHOTS");
            if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/route-zh.png"));
            QTRY_COMPARE_WITH_TIMEOUT(map->property("walkFacing").toInt(),2,3500);
            if (!dir.isEmpty()) QVERIFY(editor.grab().save(dir+"/route-turn.png"));
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
        }
        const auto person=canvas->visibleActors().last();
        QCOMPARE(person.position,QPoint(340,145));
        auto clock=editor.findChild<QTimeEdit*>();
        QVERIFY(clock);
        QSignalSpy clicked(canvas,&Canvas::actorClicked);
        QTimer::singleShot(0,canvas,[person]{
            if (auto menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                for (auto action:menu->actions()) {
                    if (action->data().toInt()!=person.row) continue;
                    menu->setActiveAction(action);
                    QTest::keyClick(menu,Qt::Key_Return);
                    return;
                }
                menu->close();
            }
        });
        QTest::mouseClick(canvas,Qt::LeftButton,{},(person.position-QPoint(0,12))*canvas->scale());
        QCOMPARE(clicked.size(),1);
        QVERIFY(editor.findChild<QComboBox*>("npcReferences")->count()>1);
        editor.findChild<QCheckBox*>("showRoutes")->click();
        auto mainWalk=editor.findChild<QPushButton*>("walkMain");
        QVERIFY(mainWalk->isEnabled());
        mainWalk->click();
        QTest::qWait(350);
        QVERIFY(canvas->visibleActors().last().position!=person.position);
        shot("npc");
        mainWalk->click();
        editor.findChild<QCheckBox*>("showRoutes")->click();
        auto npcLayer=editor.findChild<QCheckBox*>("showNpcs");
        npcLayer->click();
        QVERIFY(canvas->visibleActors().isEmpty());
        npcLayer->click();
        nav->setCurrentIndex(0);
        auto sceneList=editor.findChild<QTreeWidget*>("scenes");
        auto modes=editor.findChild<QButtonGroup*>("overlay");
        QCOMPARE(modes->buttons().size(),6);
        for (int i=5;i>=0;--i) {
            QVERIFY(modes->button(i)->isVisible());
            QTest::mouseClick(modes->button(i),Qt::LeftButton);
            QCOMPARE(modes->checkedId(),i);
            if (i==4) shot("attributes");
        }
        QVERIFY(sceneList->isVisible());
        QCOMPARE(sceneList->topLevelItemCount(),7);
        QCOMPARE(sceneList->topLevelItem(0)->checkState(0),Qt::Checked);
        QCOMPARE(sceneList->topLevelItem(3)->checkState(0),Qt::Checked);
        QCOMPARE(sceneList->topLevelItem(5)->checkState(0),Qt::Checked);
        QVERIFY(!save->isEnabled());
        sceneList->topLevelItem(2)->setCheckState(0,Qt::Checked);
        sceneList->topLevelItem(4)->setCheckState(0,Qt::Checked);
        QVERIFY(!editor.findChild<QPushButton*>("paint")->isEnabled());
        QVERIFY(!save->isEnabled());
        shot("progress");
        editor.findChild<QPushButton*>("base")->click();
        editor.findChild<QComboBox*>("region")->setCurrentText("EU");
        QVERIFY(!editor.findChild<QPushButton*>("base")->isEnabled());
        editor.findChild<QComboBox*>("region")->setCurrentText("JP");
        QVERIFY(editor.findChild<QPushButton*>("paint")->isEnabled());
        QVERIFY(!save->isEnabled());
        QTest::mousePress(atlas,Qt::LeftButton,{},QPoint(3,3));
        dragTo(atlas,QPoint(23,23));
        QTest::mouseRelease(atlas,Qt::LeftButton,{},QPoint(23,23));
        QVERIFY(editor.findChild<QPushButton*>("paint")->isChecked());
        QTest::mouseClick(canvas,Qt::LeftButton,{},QPoint(200,200));
        QVERIFY(save->isEnabled());
        editor.findChild<QPushButton*>("undo")->click();
        editor.findChild<QPushButton*>("inspect")->click();
        QTest::mouseClick(canvas,Qt::LeftButton,{},QPoint(200,200));
        QTimer::singleShot(0,[]{
            auto dialog=qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->setTextValue("Garden");
            dialog->accept();
        });
        editor.findChild<QPushButton*>("addScene")->click();
        QCOMPARE(sceneList->topLevelItemCount(),8);
        QCOMPARE(sceneList->topLevelItem(7)->checkState(0),Qt::Checked);
        QTimer::singleShot(0,[]{
            auto dialog=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->button(QMessageBox::Yes)->click();
        });
        editor.findChild<QPushButton*>("removeScene")->click();
        QCOMPARE(sceneList->topLevelItemCount(),7);
        QCOMPARE(canvas->width(),128*8*2);
        QVERIFY(!save->isEnabled());
        editor.findChild<QPushButton*>("erase")->click();
        QTest::mouseClick(canvas,Qt::LeftButton,{},QPoint(5,5));
        QVERIFY(save->isEnabled());
        editor.findChild<QPushButton*>("undo")->click();
        QVERIFY(!save->isEnabled());
        editor.findChild<QPushButton*>("redo")->click();
        QVERIFY(save->isEnabled());
        editor.findChild<QPushButton*>("undo")->click();
        for (const QString lang : {"en","de","ja","zh_CN"}) {
            lng->setCurrentIndex(lng->findData(lang));
            QCOMPARE(lng->currentData().toString(),lang);
            QVERIFY(!save->isEnabled());
            QCOMPARE(save->font().family(),QApplication::font().family());
            QCOMPARE(save->font().pointSizeF(),QApplication::font().pointSizeF());
            if (lang!="zh_CN") shot("farm-"+lang);
        }
        auto bg2=editor.findChild<QCheckBox*>("visible1");
        bg2->click();
        for (int i=0;i<4;++i) {
            QVERIFY(layer->button(i)->isVisible());
            QTest::mouseClick(layer->button(i),Qt::LeftButton);
            QCOMPARE(layer->checkedId(),i);
            QVERIFY(!bg2->isChecked());
        }
        auto events = editor.findChild<QTreeWidget*>("events");
        QVERIFY(events->topLevelItemCount()>0);
        for (int i=0;i<events->topLevelItemCount();++i) {
            auto item = events->topLevelItem(i);
            if (item->text(1).contains("0154")) {
                emit events->itemActivated(item,1);
                break;
            }
        }
        auto src = editor.findChild<QPlainTextEdit*>("source");
        QVERIFY(src->toPlainText().contains("ITEM_FOOD_HONEY"));
        auto scriptEdit=editor.findChild<SourceEdit*>("source");
        auto token=QRegularExpression("gText_\\w+").match(scriptEdit->toPlainText()).captured();
        QVERIFY(!token.isEmpty());
        emit scriptEdit->follow(token);
        QCOMPARE(regional->textCursor().selectedText(),token);
        QVERIFY(regional->findChild<QWidget*>("lineNumbers")->isVisible());
        QVERIFY(scriptEdit->findChild<QWidget*>("lineNumbers")->isVisible());
        auto hit=regional->cursorRect().center()-QPoint(4,0);
        QTest::mouseDClick(regional->viewport(),Qt::LeftButton,{},hit);
        QCOMPARE(scriptEdit->textCursor().selectedText(),token);
        QVERIFY(!scriptEdit->extraSelections().isEmpty());
        shot("mary");
        editor.findChild<SourceEdit*>("regional")->setFocus();
        src=regional;
        QVERIFY(src->toPlainText().contains("はちの巣"));
        shot("events");
        // The doghouse script has translations of different lengths and page counts.
        auto region=editor.findChild<QComboBox*>("region");
        auto heading=editor.findChild<QLabel*>("sourceTitle");
        QVERIFY(heading && !editor.findChild<QTabBar*>("sourceTabs"));
        auto browser=editor.findChild<QScrollArea*>("canvasView");
        sceneList->topLevelItem(2)->setCheckState(0,Qt::Checked);
        sceneList->topLevelItem(4)->setCheckState(0,Qt::Checked);
        for (int i=0;i<events->topLevelItemCount();++i) {
            auto item=events->topLevelItem(i);
            if (item->text(1).contains("0155")) {
                events->setCurrentItem(item);
                emit events->itemActivated(item,1);
                break;
            }
        }
        regional->setFocus();
        QVERIFY(src->find("…んだけど"));
        const QString selectedScript=events->currentItem()->data(1,Qt::UserRole).toString();
        const auto cell=canvas->selected();
        QVERIFY(cell.x()>=0);
        emit canvas->requestZoom(1,cell*canvas->pitch());
        QCoreApplication::processEvents();
        const auto x=browser->horizontalScrollBar()->value();
        const auto y=browser->verticalScrollBar()->value();
        const int zoomed=canvas->scale();
        modes->button(2)->click();
        for (const QString code: {"US","EU","DE","JP"}) {
            region->setCurrentText(code);
            QCoreApplication::processEvents();
            QCOMPARE(region->currentText(),code);
            QVERIFY(!src->isHidden() && src->isVisible());
            QCOMPARE(heading->toolTip(),regional->toolTip());
            QVERIFY(src->toolTip().contains("/text/"+code.toLower()+"/"));
            const auto prefix=src->toPlainText().left(src->textCursor().position()+1);
            QVERIFY(prefix.contains("AfterCollection[]"));
            if (code!="DE") QVERIFY(prefix.contains("\\p"));
            QCOMPARE(canvas->scale(),zoomed);
            QCOMPARE(canvas->selected(),cell);
            QCOMPARE(layer->checkedId(),3);
            QVERIFY(!bg2->isChecked());
            QCOMPARE(modes->checkedId(),2);
            // The terrain layer gives the former atlas space to the attribute rows.
            QVERIFY(!atlas->isVisible() && events->isVisible());
            QVERIFY(editor.findChild<QScrollArea*>("attributeScroll")->isVisible());
            QCOMPARE(sceneList->topLevelItem(2)->checkState(0),Qt::Checked);
            QCOMPARE(sceneList->topLevelItem(4)->checkState(0),Qt::Checked);
            QCOMPARE(browser->horizontalScrollBar()->value(),x);
            QCOMPARE(browser->verticalScrollBar()->value(),y);
            QVERIFY(events->currentItem());
            QCOMPARE(events->currentItem()->data(1,Qt::UserRole).toString(),selectedScript);
            QVERIFY(!save->isEnabled());
            if (code=="US") shot("compare-us");
            if (code=="JP") shot("compare-jp");
        }
        auto localization=editor.findChild<QComboBox*>("localization");
        QVERIFY(localization && localization->isVisible());
        QVERIFY(localization->findData("zh-cn")>0);
        const auto originalScript=scriptEdit->toPlainText();
        localization->setCurrentIndex(localization->findData("zh-cn"));
        for (const auto code:{"US","EU","DE","JP"}) {
            region->setCurrentText(code);
            QCOMPARE(region->currentText(),QString(code));
            QCOMPARE(localization->currentData().toString(),QString("zh-cn"));
            QCOMPARE(scriptEdit->toPlainText(),originalScript);
            QVERIFY(regional->toolTip().contains("/text/zh-cn/script/"));
            QVERIFY(regional->toPlainText().contains("真实之玉"));
            QVERIFY(regional->toPlainText().left(regional->textCursor().position()).contains("AfterCollection[]"));
            QCOMPARE(events->currentItem()->data(1,Qt::UserRole).toString(),selectedScript);
            QCOMPARE(canvas->selected(),cell);
            QCOMPARE(canvas->scale(),zoomed);
        }
        shot("localized-zh-cn");
        localization->setCurrentIndex(0);
        QVERIFY(regional->toolTip().contains("/text/jp/script/"));
        for (const QString lang: {"en","ja","de","zh_CN"}) {
            const auto cursor=src->textCursor().position();
            lng->setCurrentIndex(lng->findData(lang));
            QCoreApplication::processEvents();
            QCOMPARE(src->textCursor().position(),cursor);
            QCOMPARE(heading->toolTip(),regional->toolTip());
            QCOMPARE(sceneList->topLevelItem(2)->checkState(0),Qt::Checked);
            QVERIFY(events->currentItem());
            QCOMPARE(events->currentItem()->data(1,Qt::UserRole).toString(),selectedScript);
            QCOMPARE(canvas->selected(),cell);
            QCOMPARE(browser->verticalScrollBar()->value(),y);
            QCOMPARE(modes->checkedId(),2);
        }
        scriptEdit->setFocus();
        src=editor.findChild<SourceEdit*>("source");
        src->moveCursor(QTextCursor::End);
        const auto scriptPosition=src->textCursor().position();
        region->setCurrentText("US");
        QCOMPARE(heading->toolTip(),scriptEdit->toolTip());
        QCOMPARE(src->textCursor().position(),scriptPosition);
        auto list = editor.findChild<QTreeWidget*>("layouts");
        auto tileMode=editor.findChild<QComboBox*>("tileMode");
        auto paint=editor.findChild<QPushButton*>("paint");
        auto inspect=editor.findChild<QPushButton*>("inspect");
        tileMode->setCurrentIndex(2);
        emit atlas->requestZoom(1,QPoint());
        const int atlasScale=atlas->scale();
        modes->button(0)->click();
        list->setCurrentItem(list->topLevelItem(63));
        QVERIFY(!editor.findChild<QComboBox*>("terrain")->isEnabled());
        QVERIFY(layer->checkedId()!=3);
        QCOMPARE(modes->checkedId(),0);
        editor.findChild<QPushButton*>("back")->click();
        QCOMPARE(layer->checkedId(),3);
        QCOMPARE(modes->checkedId(),0);
        QCOMPARE(tileMode->currentIndex(),2);
        QCOMPARE(atlas->scale(),atlasScale);
        QVERIFY(!bg2->isChecked());
        QCOMPARE(list->currentItem()->data(1,Qt::UserRole).toString(),QString("farm"));
        auto catalog=editor.findChild<QTreeWidget*>("allEvents");
        nav->setCurrentIndex(1);
        for (auto link:{QString("0351_:farmhouse:terrain."),QString("0572_:mothers_hill_middle:game_world.cc"),
                       QString("0978_:mine_starting_floor:world_saved_map.cc")}) {
            auto prefix=link.section(':',0,0);
            editor.findChild<QLineEdit*>("filter")->setText(prefix);
            auto event=catalog->findItems(prefix,Qt::MatchStartsWith).value(0);
            QVERIFY(event && !event->isHidden());
            emit catalog->itemClicked(event,0);
            QCOMPARE(list->currentItem()->data(1,Qt::UserRole).toString(),link.section(':',1,1));
            QVERIFY(!list->currentItem()->isHidden());
            QVERIFY(editor.findChild<QComboBox*>("eventLinks")->findText(link.section(':',2),Qt::MatchContains)>=0);
            if (link.section(':',1,1)!="farm") editor.findChild<QPushButton*>("back")->click();
        }
        nav->setCurrentIndex(0);
        auto stable=catalog->findItems("0165_",Qt::MatchStartsWith);
        QVERIFY(!stable.isEmpty());
        emit catalog->itemClicked(stable.first(),0);
        QCOMPARE(list->currentItem()->data(1,Qt::UserRole).toString(),QString("horse_stable"));
        QVERIFY(scriptEdit->toPlainText().contains("MAP_HORSE_STABLE"));
        editor.findChild<QPushButton*>("back")->click();
        QCOMPARE(list->currentItem()->data(1,Qt::UserRole).toString(),QString("farm"));
        QVERIFY(scriptEdit->toPlainText().contains("0155_"));
        editor.findChild<QPushButton*>("base")->click();
        layer->button(2)->click();
        modes->button(1)->click();
        paint->click();
        list->setCurrentItem(list->topLevelItem(2));
        QVERIFY(paint->isChecked());
        QCOMPARE(layer->checkedId(),2);
        QCOMPARE(modes->checkedId(),1);
        QCOMPARE(tileMode->currentIndex(),2);
        QVERIFY(!bg2->isChecked());
        list->setCurrentItem(list->topLevelItem(1));
        QVERIFY(inspect->isChecked() && !paint->isEnabled());
        QCOMPARE(modes->checkedId(),1);
        editor.findChild<QPushButton*>("back")->click();
        QVERIFY(paint->isChecked());
        QCOMPARE(layer->checkedId(),2);
        QCOMPARE(modes->checkedId(),1);
        QCOMPARE(tileMode->currentIndex(),2);
        QCOMPARE(atlas->scale(),atlasScale);
        QVERIFY(!save->isEnabled());
    }
};

QTEST_MAIN(EditorTest)
#include "editor_test.moc"
