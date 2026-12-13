#include "editor.h"

#include <QtTest>
#include <QtWidgets>

class EditorTest : public QObject
{
    Q_OBJECT
private slots:
    void extensionWorkflow()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,tmp.path());
        QCoreApplication::setOrganizationName("fomtmap-test");
        const QString game=qEnvironmentVariable("FOMT_SOURCE");
        auto readFile=[](const QString &path){
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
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
        copy("src/graphics.c");
        const QByteArray farm="#include \"data/maps/farm/layout.inc\"\n";
        const QByteArray custom="#include \"data/maps/custom/layout.inc\"\n";
        put("src/map_data.cc",farm);
        put("src/map_terrain.cc","#include \"data/maps/farm/terrain.inc\"\n");
        copy("data/maps/farm/layout.inc");
        copy("data/maps/farm/terrain.inc");
        for (const auto &name : {"farm_and_tutorial_tiles.bmp","farm_day_and_tutorial_palette.pal",
                                 "farm_night_palette.pal","farm_layer_0.map","farm_layer_1.map","farm_layer_2.map"})
            copy(QString("graphics/maps/farm/")+name);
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
        put("data/maps/custom/layout.inc",readFile(game+"/data/maps/farm/layout.inc"));
        put("src/map_data.cc","// #include \"data/maps/removed/layout.inc\"\n"+custom+farm);
        put("data/scripts/another_file.mary.c","void Start(void) {\n CallScript(VisitOrchard);\n}\n");
        put("data/scripts/fruit.mary.c","#include \"fruit.mary.h\"\nvoid VisitOrchard(void) {\n}\n");
        put("text/jp/script/fruit.mary.h","mary_text_table { const char fruit[] = \"fruit\"; }");
        put("data/scripts/fomt_scripts.mary.h","mary_script_table {\n NULL,\n Start,\n VisitOrchard,\n};");
        reload->click();
        QCOMPARE(list->topLevelItemCount(),2);
        QCOMPARE(list->currentItem()->text(1),QString("farm"));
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
        editor.findChild<QTabBar*>("sourceTabs")->setCurrentIndex(1);
        QVERIFY(viewer->toPlainText().contains("mary_text_table"));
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
        const auto bytes=readFile(tmp.filePath("graphics/maps/farm/farm_layer_0.map"));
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
        put("src/map_data.cc",farm);
        QVERIFY(QFile::remove(tmp.filePath("data/scripts/fruit.mary.c")));
        reload->click();
        QCOMPARE(list->topLevelItemCount(),1);
        QCOMPARE(scripts->count(),1);
        QCOMPARE(list->currentItem()->text(1),QString("farm"));
        Project verify;
        verify.open(tmp.path(),"jp");
        verify.load("farm");
        QCOMPARE(verify.map.grid.at(0),5);
        QVERIFY(verify.warnings.contains("Missing CallScript target: VisitOrchard"));
        QVERIFY(verify.warnings.contains("Table entry without definition: VisitOrchard"));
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
        auto tabs=editor.findChild<QTabWidget*>("tabs");
        auto sceneList=editor.findChild<QTreeWidget*>("scenes");
        auto modes=editor.findChild<QButtonGroup*>("overlay");
        QCOMPARE(modes->buttons().size(),5);
        for (int i=4;i>=0;--i) {
            QVERIFY(modes->button(i)->isVisible());
            QTest::mouseClick(modes->button(i),Qt::LeftButton);
            QCOMPARE(modes->checkedId(),i);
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
        tabs->setCurrentIndex(0);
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
        shot("mary");
        editor.findChild<QTabBar*>("sourceTabs")->setCurrentIndex(1);
        QVERIFY(src->toPlainText().contains("はちの巣"));
        shot("events");
        // The doghouse script has translations of different lengths and page counts.
        auto region=editor.findChild<QComboBox*>("region");
        auto page=editor.findChild<QTabBar*>("sourceTabs");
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
        page->setCurrentIndex(1);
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
            QCOMPARE(page->currentIndex(),1);
            QVERIFY(src->toolTip().contains("/text/"+code.toLower()+"/"));
            const auto prefix=src->toPlainText().left(src->textCursor().position()+1);
            QVERIFY(prefix.contains("AfterCollection[]"));
            if (code!="DE") QVERIFY(prefix.contains("\\p"));
            QCOMPARE(canvas->scale(),zoomed);
            QCOMPARE(canvas->selected(),cell);
            QCOMPARE(layer->checkedId(),3);
            QVERIFY(!bg2->isChecked());
            QCOMPARE(modes->checkedId(),2);
            QCOMPARE(tabs->currentIndex(),1);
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
        for (const QString lang: {"en","ja","de","zh_CN"}) {
            const auto cursor=src->textCursor().position();
            lng->setCurrentIndex(lng->findData(lang));
            QCoreApplication::processEvents();
            QCOMPARE(src->textCursor().position(),cursor);
            QCOMPARE(page->currentIndex(),1);
            QCOMPARE(sceneList->topLevelItem(2)->checkState(0),Qt::Checked);
            QVERIFY(events->currentItem());
            QCOMPARE(events->currentItem()->data(1,Qt::UserRole).toString(),selectedScript);
            QCOMPARE(canvas->selected(),cell);
            QCOMPARE(browser->verticalScrollBar()->value(),y);
            QCOMPARE(modes->checkedId(),2);
        }
        page->setCurrentIndex(0);
        src->moveCursor(QTextCursor::End);
        const auto scriptPosition=src->textCursor().position();
        region->setCurrentText("US");
        QCOMPARE(page->currentIndex(),0);
        QCOMPARE(src->textCursor().position(),scriptPosition);
        auto list = editor.findChild<QTreeWidget*>("layouts");
        list->setCurrentItem(list->topLevelItem(63));
        QVERIFY(!editor.findChild<QComboBox*>("terrain")->isEnabled());
        editor.findChild<QPushButton*>("back")->click();
        QCOMPARE(list->currentItem()->data(1,Qt::UserRole).toString(),QString("farm"));
    }
};

QTEST_MAIN(EditorTest)
#include "editor_test.moc"
