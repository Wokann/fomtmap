#include "preferences.h"
#include "editor.h"
#include "routeplayer.h"

#include <QtWidgets>
#include <algorithm>

namespace {
QString number(int n) { return QString::number(n); }
QString hex(int n) { return QString("0x%1").arg(n, 4, 16, QChar('0')); }
QString pretty(QString name) { return name.replace('_', ' '); }
QString shortScript(const QString &symbol) { return QString(symbol).remove("EventScript_"); }
constexpr int NoTile = 0x3ff;

class Stroke : public QUndoCommand
{
public:
    Stroke(std::function<void(bool)> fn) : change(std::move(fn)) {}
    void undo() override { change(false); }
    void redo() override { change(true); }
private:
    std::function<void(bool)> change;
};

struct FieldStroke final : Stroke { using Stroke::Stroke; };

class AttributeRow final : public QWidget {
public:
    QToolButton *key=new QToolButton(this);
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button()==Qt::LeftButton) key->click();
        else QWidget::mousePressEvent(event);
    }
};

// Keep the complete event list out of idle rows. A large map can have hundreds of pickers.
class TerrainPicker final : public QComboBox {
    QStringListModel *scripts;
    void prepare() {
        if (model()==scripts) return;
        const auto text=currentText();
        setModel(scripts);
        setCurrentIndex(scripts->stringList().indexOf(text));
        setEditText(text);
        lineEdit()->selectAll();
    }
public:
    explicit TerrainPicker(QStringListModel *model):scripts(model) {}
    void showPopup() override { prepare(); QComboBox::showPopup(); }
    void focusInEvent(QFocusEvent *event) override {
        prepare();
        QComboBox::focusInEvent(event);
    }
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }
};

QWidget *row(std::initializer_list<QWidget*> widgets, int spacing = 6)
{
    auto box = new QWidget;
    auto line = new QHBoxLayout(box);
    line->setContentsMargins(0,0,0,0);
    line->setSpacing(spacing);
    for (auto w : widgets) {
        if (w) line->addWidget(w);
        else line->addStretch();
    }
    return box;
}

void panTo(QScrollArea *view, QPoint offset)
{
    view->horizontalScrollBar()->setValue(offset.x());
    view->verticalScrollBar()->setValue(offset.y());
}
QPoint scrollPos(QScrollArea *view)
{
    return {view->horizontalScrollBar()->value(), view->verticalScrollBar()->value()};
}
}

void Editor::bind(QObject *object, const QString &key, const char *property)
{
    translations.append([=]{ object->setProperty(property, t(key)); });
}

void Editor::choices(QComboBox *combo, const QStringList &names)
{
    combo->addItems(names);
    translations.append([=]{
        for (int i = 0; i < names.size(); ++i) combo->setItemText(i, t(names[i]));
    });
}

QPushButton *Editor::button(const QString &key, const QString &name)
{
    auto b = new QPushButton;
    if (!name.isEmpty()) b->setObjectName(name);
    if (!key.isEmpty()) bind(b, key);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

QLabel *Editor::label(const QString &key)
{
    auto l = new QLabel;
    if (!key.isEmpty()) bind(l, key);
    l->setTextFormat(Qt::PlainText);
    return l;
}

Editor::~Editor()
{
    // Tearing down a focused editor can emit focusChanged after its toolbar is gone.
    disconnect(qApp,&QApplication::focusChanged,this,nullptr);
    edits.disconnect(this);
}

Editor::Editor(const QString &language, QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle("fomtmap");
    setMinimumSize(975, 640);
    const QSize area = screen()->availableGeometry().size();
    resize(qMin(1480, area.width() - 44), qMin(944, area.height() - 72));
    setStyleSheet(R"(
        QMainWindow, QStatusBar {background:#f6f7f3}
        QWidget {color:#203d3a}
        QMenuBar {background:#fbfcf9; padding:1px 6px}
        QMenuBar::item {padding:3px 10px; background:transparent}
        QMenuBar::item:selected, QMenu::item:selected {background:#d5ede2; color:#105d49}
        QMenuBar::item:pressed {background:#166957; color:white}
        QMenu {background:white; border:1px solid #b9cdc5; padding:4px}
        QMenu::item {padding:5px 28px 5px 25px; border-radius:3px}
        QMenu::item:disabled, QMenuBar::item:disabled {color:#849c96}
        QMenu::separator {height:1px; background:#dfe7e3; margin:4px 7px}
        QDockWidget::title {background:#e7efeb; color:#30564f; padding:4px 6px}
        QMainWindow::separator {background:#d6e2dc; width:4px; height:4px}
        QMainWindow::separator:hover {background:#62a992}
        QToolBar {background:#f6f8f6; spacing:3px; padding:3px; border-bottom:1px solid #cbdad4}
        QToolBar::separator {width:1px; background:#bccfc8; margin:3px 5px}
        #top {background:#143e39}
        #top QLabel {color:#d3e5de}
        #top #wordmark {color:#f4f7e2}
        #top QPushButton {color:#fff; background:#29534e; border-color:#406960}
        #top QPushButton:hover {background:#416e65}
        #top QPushButton:disabled {color:#87a7a2}
        #top #save:enabled {background:#f3c66b; color:#203d3a; border-color:#f3c66b}
        #left, #right, #sourcePanel, #middle {background:#fbfcf9}
        #canvasView {background:#dfe7e3; border:0}
        #canvasView > QWidget > QWidget {background:transparent}
        #caption {color:#52706a}
        #changed {color:#b05b20}
        QSplitter::handle {background:#d9e1dc}
        QPushButton, QComboBox, QLineEdit, QSpinBox {
            background:white; border:1px solid #ccd9d4; border-radius:5px;
            padding:3px 6px; min-height:18px
        }
        QPushButton:hover {background:#e4f1e9; border-color:#80b4a6}
        QPushButton:checked {background:#166957; border-color:#166957; color:white}
        QPushButton:disabled, QCheckBox:disabled {color:#9badab}
        QComboBox {padding-right:18px}
        QLineEdit:focus, QComboBox:focus {border-color:#49a68d}
        QComboBox QLineEdit, QAbstractSpinBox QLineEdit {border:none; padding:0; min-height:0}
        QTreeWidget, QPlainTextEdit, QScrollArea {background:#fff; border:1px solid #dee6e0; border-radius:4px}
        QTreeWidget::item {padding:2px 3px}
        QTreeWidget::item:hover {background:#edf4ed}
        QTreeWidget::item:selected {background:#d5ede2; color:#105d49}
        QHeaderView::section {border:0; background:#edf2ee; padding:5px; color:#536e69}
        QTabWidget::pane {border:0}
        QTabBar::tab {padding:4px 10px; color:#67817c; border-bottom:2px solid #dfe7e3}
        QTabBar::tab:selected {color:#116d58; border-bottom:2px solid #116d58}
        QStatusBar::item {border:0}
        QToolTip {background:#173c39; color:white; padding:5px; border:0}
    )");
    auto main = new QWidget;
    auto root = new QVBoxLayout(main);
    root->setContentsMargins(0,0,0,0);
    root->setSpacing(0);
    root->addWidget(toolbar());
    buildWorkspace();
    pages=new QTabWidget;
    pages->setObjectName("workPages");
    pages->addTab(workViews,"");
    routePage=new QWidget;
    routePage->setObjectName("routePage");
    (new QVBoxLayout(routePage))->setContentsMargins(0,0,0,0);
    pages->addTab(routePage,"");
    pages->setTabEnabled(1,false);
    pages->tabBar()->hide();
    translations.append([this]{
        pages->setTabText(0,t("Map"));
        pages->setTabText(1,t("Edit route"));
    });
    root->addWidget(pages,1);
    connect(pages,&QTabWidget::currentChanged,this,[this](int index){
        if (index==1) {
            setScriptExpanded(false);
            mainPlayer->pause();
            if (!routePage->layout()->count()) editRoute();
        } else if (auto play=routePage->findChild<RoutePlayer*>()) {
            play->pause();
        }
        const bool onMap=pages->currentIndex()==0;
        findChild<QWidget*>("top")->setVisible(onMap);
        statusBar()->setVisible(onMap);
        suspendFloats(!onMap);
    });
    setCentralWidget(main);
    statusBar()->addWidget(status = label(""),1);
    statusBar()->addPermanentWidget(changed = label(""));
    changed->setObjectName("changed");
    pages->hide();
    auto blank=new QWidget;
    blank->setObjectName("emptyProject");
    auto welcome=new QVBoxLayout(blank);
    welcome->addStretch();
    auto start=button("Open project","openBlank");
    welcome->addWidget(start,0,Qt::AlignCenter);
    welcome->addStretch();
    root->addWidget(blank,1);
    connect(start,&QPushButton::clicked,this,&Editor::chooseProject);
    findChild<QPushButton*>("reload")->setEnabled(false);
    connect(mary,&QPlainTextEdit::textChanged,this,&Editor::updateNpcReferences);
    connect(canvas,&Canvas::actorClicked,this,[this](int row){
        const auto &people=canvas->visibleActors();
        auto hit=std::find_if(people.cbegin(),people.cend(),[row](const auto &person){return person.row==row;});
        if (hit==people.cend()) return;
        QMenu menu(this);
        for (const auto &person:people) {
            if (person.position!=hit->position) continue;
            auto item=routes->topLevelItem(person.row);
            if (item) menu.addAction(item->icon(0),item->text(0))->setData(person.row);
        }
        if (menu.actions().size()>1) {
            const bool running=mainPlayer->playing();
            if (running) mainPlayer->pause();
            auto choice=menu.exec(QCursor::pos());
            if (running) mainPlayer->playNow();
            if (!choice) return;
            row=choice->data().toInt();
        }
        auto catalog=findChild<QTabWidget*>("catalog");
        if (project.schedules.isEmpty()) catalog->setCurrentIndex(2);
        if (auto item=routes->topLevelItem(row); item && item->isHidden()) {
            search->clear();
            if (item->isHidden()) {
                auto filter=catalog->findChild<QCheckBox*>("filterTime");
                QSignalBlocker guard(filter);
                filter->setChecked(false);
                routes->setProperty("minute",-1);
                updateMaps();
            }
        }
        showNpc(row);
        if (!project.schedules.isEmpty()) timeline();
    });
    for (auto b : {backButton, saveButton, undoButton, redoButton}) b->setEnabled(false);
    connect(&edits, &QUndoStack::canUndoChanged,this,&Editor::editActions);
    connect(&edits, &QUndoStack::canRedoChanged,this,&Editor::editActions);
    connect(&edits, &QUndoStack::indexChanged,this,&Editor::editActions);
    for (auto editor:{mary,regional}) {
        connect(editor,&QPlainTextEdit::undoAvailable,this,&Editor::editActions);
        connect(editor,&QPlainTextEdit::redoAvailable,this,&Editor::editActions);
        connect(editor->document(),&QTextDocument::modificationChanged,this,&Editor::updateDirty);
    }
    connect(qApp,&QApplication::focusChanged,this,[this](QWidget*,QWidget *current){
        if (current==mary || current==regional) activateSource(static_cast<SourceEdit*>(current));
        editActions();
    });
    connect(showItems,&QCheckBox::toggled,this,&Editor::updateFieldItems);
    connectFieldTools();
    connect(canvas,&Canvas::fieldClicked,this,[this](QPoint pixel){
        QList<int> rows;
        QMenu menu(this);
        for (const auto &marker:canvas->fieldMarkers()) if (marker.hit(pixel)) {
            rows<<marker.row;
            menu.addAction(fieldList->topLevelItem(marker.row)->text(0))->setData(marker.row);
        }
        if (rows.isEmpty()) return;
        int row=rows.first();
        if (rows.size()>1) {
            auto selected=menu.exec(QCursor::pos());
            if (!selected) return;
            row=selected->data().toInt();
        }
        findChild<QTabWidget*>("catalog")->setCurrentIndex(3);
        fieldList->setCurrentItem(fieldList->topLevelItem(row));
        inspect({pixel.x()/8,pixel.y()/8},false);
    });
    connect(canvas,&Canvas::fieldActivated,this,[this](QPoint pixel){
        for (const auto &marker:canvas->fieldMarkers()) if (marker.hit(pixel)) {
            fieldList->setCurrentItem(fieldList->topLevelItem(marker.row));
            openFieldScript();
            return;
        }
    });
    setupMenus();
    QString lang = language.isEmpty() ? editorSettings().value("language", "zh_CN").toString() : language;
    const int index=languageBox->findData(Language::normalize(lang));
    languageBox->setCurrentIndex(index<0?languageBox->findData("en"):index);
    translate();
    setupPreferences();
    connect(languageBox,&QComboBox::currentIndexChanged,this,[this]{
        translate();
        editorSettings().setValue("language", t.code());
    });
}

QWidget *Editor::toolbar()
{
    auto top = new QWidget;
    top->setObjectName("top");
    auto line = new QHBoxLayout(top);
    line->setContentsMargins(9,5,9,5);
    line->setSpacing(4);
    auto brand = new QLabel("fomtmap");
    brand->setObjectName("wordmark");
    line->addWidget(brand);
    line->addSpacing(12);
    auto open = button("Open project","open");
    auto reload = button("Rescan","reload");
    reload->setShortcut(QKeySequence::Refresh);
    bind(reload,"Reload the source tree (F5)","toolTip");
    connect(reload,&QPushButton::clicked,this,&Editor::rescan);
    backButton = button("Back","back");
    saveButton = button("Save","save");
    undoButton = button("Undo","undo");
    redoButton = button("Redo","redo");
    for (auto b : {open,reload,backButton,saveButton,undoButton,redoButton}) line->addWidget(b);
    open->setShortcut(QKeySequence::Open);
    saveButton->setShortcut(QKeySequence::Save);
    undoButton->setShortcut(QKeySequence::Undo);
    redoButton->setShortcut(QKeySequence::Redo);
    backButton->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    connect(open,&QPushButton::clicked,this,&Editor::chooseProject);
    connect(backButton,&QPushButton::clicked,this,&Editor::back);
    connect(saveButton,&QPushButton::clicked,this,[this]{save();});
    connect(undoButton,&QPushButton::clicked,this,[this]{
        if (source->hasFocus()) source->undo();
        else if (edits.canUndo()) edits.undo();
        else restoreExtension(false);
    });
    connect(redoButton,&QPushButton::clicked,this,[this]{
        if (source->hasFocus()) source->redo();
        else if (edits.canRedo()) edits.redo();
        else restoreExtension(true);
    });
    line->addSpacing(12);
    mapTitle=label("");
    mapTitle->setObjectName("title");
    mapTitle->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    sizeInfo=label("");
    line->addWidget(mapTitle,1);
    line->addWidget(sizeInfo);
    line->addSpacing(18);
    regionBox = new QComboBox;
    regionBox->setObjectName("region");
    regionBox->addItems({"JP","US","EU","DE"});
    line->addWidget(label("Game region"));
    line->addWidget(regionBox);
    line->addSpacing(8);
    localizationBox=new QComboBox;
    localizationBox->setObjectName("localization");
    localizationBox->addItem(t("Follow region"),QString());
    localizationBox->setEnabled(false);
    localizationBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    localizationBox->setMinimumContentsLength(10);
    line->addWidget(label("Game text"));
    line->addWidget(localizationBox);
    line->addSpacing(8);
    connect(localizationBox,&QComboBox::currentIndexChanged,this,[this]{
        if (project.root.isEmpty()) return;
        const auto target=localizationBox->currentData().toString();
        QSignalBlocker guard(localizationBox);
        localizationBox->setCurrentIndex(localizationBox->findData(project.localization));
        switchRegion(project.region,target);
    });
    languageBox = new QComboBox;
    languageBox->setObjectName("language");
    for (const auto &code:t.codes()) languageBox->addItem(t.name(code),code);
    languageBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    languageBox->setMinimumContentsLength(9);
    line->addWidget(label("Interface"));
    line->addWidget(languageBox);
    connect(regionBox,&QComboBox::currentTextChanged,this,[this](const QString &value){
        if (project.root.isEmpty()) {
            editorSettings().setValue("region",value.toLower());
            return;
        }
        const auto target=value.toLower();
        QSignalBlocker guard(regionBox);
        // A pending save belongs to the old region, including its visible label.
        regionBox->setCurrentText(project.region.toUpper());
        switchRegion(target,project.localization);
    });
    return top;
}

QWidget *Editor::browser()
{
    auto left = new QWidget;
    left->setObjectName("left");
    left->setMinimumWidth(165);
    auto panel = new QVBoxLayout(left);
    panel->setContentsMargins(5,5,5,5);
    panel->setSpacing(4);
    auto catalog=new QTabWidget;
    catalog->setObjectName("catalog");
    search = new QLineEdit;
    search->setObjectName("filter");
    bind(search,"Find by name or ID","placeholderText");
    search->setClearButtonEnabled(true);
    panel->addWidget(search);
    maps = new QTreeWidget;
    maps->setObjectName("layouts");
    maps->setHeaderHidden(true);
    maps->setRootIsDecorated(false);
    maps->setColumnCount(2);
    maps->setColumnWidth(0,35);
    maps->setUniformRowHeights(true);
    maps->setTextElideMode(Qt::ElideRight);
    allEvents=new QTreeWidget;
    allEvents->setObjectName("allEvents");
    allEvents->setHeaderHidden(true);
    allEvents->setRootIsDecorated(false);
    allEvents->setUniformRowHeights(true);
    auto mapPanel=new QWidget;
    auto mapBox=new QVBoxLayout(mapPanel);
    mapBox->setContentsMargins(0,0,0,0);
    mapBox->addWidget(maps,1);
    auto duplicate=button("Duplicate layout","duplicateLayout");
    auto drop=button("","removeLayout");
    drop->setText("−");
    bind(drop,"Remove layout","toolTip");
    auto extend=button("Expand map","extendLayout");
    mapBox->addWidget(row({duplicate,extend,drop},3));
    auto location=button("Location layouts","locationLayouts");
    mapBox->addWidget(location);
    location->hide();
    connect(location,&QPushButton::clicked,this,&Editor::manageLocation);
    connect(extend,&QPushButton::clicked,this,&Editor::extendLayout);
    connect(duplicate,&QPushButton::clicked,this,[this]{manageLayout(false);});
    connect(drop,&QPushButton::clicked,this,[this]{manageLayout(true);});
    catalog->addTab(mapPanel,"");
    auto eventPanel=new QWidget;
    auto eventBox=new QVBoxLayout(eventPanel);
    eventBox->setContentsMargins(0,0,0,0);
    eventBox->addWidget(allEvents,1);
    auto links=new QComboBox;
    links->setObjectName("eventLinks");
    links->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    eventBox->addWidget(links);
    auto create=button("New event","newEvent");
    auto unlink=button("Unbind","unbindEvent");
    auto erase=button("","removeEvent");
    erase->setText("−");
    bind(erase,"Delete event","toolTip");
    eventBox->addWidget(row({create,unlink,erase}));
    connect(create,&QPushButton::clicked,this,[this]{createEvent();});
    connect(unlink,&QPushButton::clicked,this,[this]{unbindEvent(true);});
    connect(erase,&QPushButton::clicked,this,&Editor::removeEvent);
    catalog->addTab(eventPanel,"");
    connect(links,&QComboBox::activated,this,[this,links](int index){
        auto target=links->itemData(index).toString();
        if (target.isEmpty()) return;
        if (!target.startsWith("src/")) {
            const auto symbol=links->property("symbol").toString();
            const bool keep=!viewedScripts.isEmpty() && viewedScripts.last()==symbol;
            if (navigate(target,true,keep) && !keep) displayScript(symbol);
            return;
        }
        QFile file(project.root+"/"+target.section(':',0,0));
        if (!file.open(QIODevice::ReadOnly)) { showError(file.errorString()); return; }
        QDialog dialog(this);
        dialog.setWindowTitle(target);
        dialog.resize(900,520);
        auto code=new QPlainTextEdit(&dialog);
        code->setReadOnly(true);
        code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        code->setPlainText(QString::fromUtf8(file.readAll()));
        auto cursor=QTextCursor(code->document()->findBlockByNumber(target.section(':',1).toInt()-1));
        cursor.select(QTextCursor::BlockUnderCursor);
        code->setTextCursor(cursor);
        (new QVBoxLayout(&dialog))->addWidget(code);
        QTimer::singleShot(0,code,&QPlainTextEdit::centerCursor);
        dialog.exec();
    });
    routes=new QTreeWidget;
    routes->setObjectName("routes");
    routes->setRootIsDecorated(false);
    routes->setIconSize({24,32});
    routes->setHeaderHidden(true);
    auto npcPanel=new QWidget;
    auto npcBox=new QVBoxLayout(npcPanel);
    npcBox->setContentsMargins(0,0,0,0);
    auto scope=new QButtonGroup(npcPanel);
    allSchedules=button("All NPCs","allSchedules");
    todaySchedules=button("Day schedule","todaySchedules");
    for (auto option:{allSchedules,todaySchedules}) {
        scope->addButton(option);
        option->setCheckable(true);
    }
    allSchedules->setChecked(true);
    bind(allSchedules,"Clear NPC filters","toolTip");
    connect(allSchedules,&QPushButton::clicked,this,[this]{
        resetNpcFilters();
        updateMaps();
    });
    connect(todaySchedules,&QPushButton::clicked,this,[this]{
        routes->setCurrentItem(nullptr);
        groupFrame=-1;
        updateMaps();
    });
    npcBox->addWidget(row({allSchedules,todaySchedules},3));
    auto filterTime=new QCheckBox;
    filterTime->setObjectName("filterTime");
    bind(filterTime,"Time");
    auto clock=new QTimeEdit(QTime(10,0));
    clock->setDisplayFormat("HH:mm");
    npcBox->addWidget(row({filterTime,clock}));
    auto details=new QSplitter(Qt::Vertical);
    details->addWidget(routes);
    details->addWidget(scheduleBrowser());
    details->setStretchFactor(0,2);
    details->setStretchFactor(1,3);
    npcBox->addWidget(details,1);
    auto routeEditor=button("Edit route","editRoute");
    routeEditor->setEnabled(false);
    auto scheduleEditor=button("Edit schedule","editSchedule");
    scheduleEditor->setEnabled(false);
    npcBox->addWidget(row({scheduleEditor,routeEditor}));
    auto timelineButton=button("Day timeline","timeline");
    timelineButton->setEnabled(false);
    npcBox->addWidget(timelineButton);
    connect(timelineButton,&QPushButton::clicked,this,&Editor::timeline);
    connect(routes,&QTreeWidget::currentItemChanged,this,[this,timelineButton](QTreeWidgetItem *item){
        timelineButton->setEnabled(item && project.schedules.contains(item->data(0,Qt::UserRole+4).toString()));
    });
    connect(scheduleEditor,&QPushButton::clicked,this,&Editor::editSchedule);
    connect(routes,&QTreeWidget::currentItemChanged,this,[this,scheduleEditor](QTreeWidgetItem *item){
        scheduleEditor->setEnabled(item && project.schedules.contains(item->data(0,Qt::UserRole+4).toString()));
    });
    connect(routeEditor,&QPushButton::clicked,this,&Editor::editRoute);
    connect(routes,&QTreeWidget::currentItemChanged,this,[this,routeEditor](QTreeWidgetItem *item){
        pages->setTabEnabled(1,routePage->layout()->count() || (item && !item->isHidden()));
        routeEditor->setEnabled(item && !item->isHidden());
    });
    npcReferences=new QComboBox;
    npcReferences->setObjectName("npcReferences");
    npcReferences->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    npcReferences->setEnabled(false);
    npcBox->addWidget(npcReferences);
    connect(npcReferences,&QComboBox::activated,this,[this](int index){
        if (index<=0) return;
        locateNpcReference(index);
    });
    auto filter=[this,clock,filterTime]{
        groupFrame=-1;
        QSignalBlocker guard(groupStart);
        if (filterTime->isChecked()) groupStart->setTime(clock->time());
        routes->setProperty("minute",filterTime->isChecked()?
            (QTime(6,0).secsTo(clock->time())/60+1440)%1440:-1);
        routes->setCurrentItem(nullptr);
        updateMaps();
    };
    connect(clock,&QTimeEdit::timeChanged,this,filter);
    connect(filterTime,&QCheckBox::toggled,this,filter);
    routes->setProperty("minute",-1);
    catalog->addTab(npcPanel,"NPC");
    catalog->addTab(fieldPanel(),"");
    catalog->setStyleSheet("QTabBar::tab {padding:5px 5px}");
    translations.append([this,catalog]{
        catalog->setTabText(0,t("Layouts"));
        catalog->setTabText(1,t("Events"));
        catalog->setTabText(3,t("Items"));
    });
    connect(catalog,&QTabWidget::currentChanged,this,[this](int index){
        search->clear();
        if (index==3) showItems->setChecked(true);
        if (index!=2 && routes->currentItem()) returnToGroup();
    });
    connect(routes,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem *item){
        showNpc(routes->indexOfTopLevelItem(item));
    });
    connect(allEvents,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem *item){
        openEvent(item->data(0,Qt::UserRole).toString());
    });
    panel->addWidget(catalog,1);
    // Keep scene selection available while browsing tiles, scripts and events.
    auto sceneFrame = new QWidget;
    sceneFrame->setObjectName("sceneFrame");
    auto sceneBox = new QVBoxLayout(sceneFrame);
    sceneBox->setContentsMargins(0,3,0,0);
    auto sceneCaption=label("Scenes");
    sceneCaption->setObjectName("caption");
    baseButton=button("Return to base","base");
    auto add=button("+","addScene");
    add->setFixedWidth(26);
    bind(add,"Local scene","toolTip");
    connect(add,&QPushButton::clicked,this,&Editor::addScene);
    auto remove=button("−","removeScene");
    remove->setFixedWidth(26);
    bind(remove,"Remove local scene","toolTip");
    connect(remove,&QPushButton::clicked,this,&Editor::removeScene);
    sceneBox->addWidget(row({sceneCaption,add,remove,nullptr,baseButton}));
    sceneList=new QTreeWidget;
    sceneList->setObjectName("scenes");
    sceneList->setColumnCount(2);
    sceneList->setRootIsDecorated(false);
    sceneList->setMinimumHeight(85);
    sceneList->header()->setSectionResizeMode(QHeaderView::Stretch);
    sceneBox->addWidget(sceneList);
    sceneInfo=label("");
    sceneInfo->setWordWrap(true);
    sceneInfo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    sceneBox->addWidget(sceneInfo);
    bind(sceneFrame,"Partial preview. Animation and other runtime effects are omitted.","toolTip");
    panel->addWidget(sceneFrame);
    issues = button("","issues");
    issues->hide();
    panel->addWidget(issues);
    connect(issues,&QPushButton::clicked,this,[this]{
        QDialog dlg(this);
        dlg.setWindowTitle(t("Source checks"));
        dlg.resize(670,380);
        auto layout = new QVBoxLayout(&dlg);
        auto text = new QPlainTextEdit(project.warnings.join("\n"));
        text->setReadOnly(true);
        layout->addWidget(text);
        dlg.exec();
    });
    connect(search,&QLineEdit::textChanged,this,&Editor::updateMaps);
    connect(maps,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem *item){
        if (!item) return;
        QString name = item->data(1,Qt::UserRole).toString();
        if (!navigate(name)) selectMap();
    });
    connect(search,&QLineEdit::returnPressed,this,[this]{
        if (maps->isHidden() || !maps->isVisible()) {
            for (int index=0;index<allEvents->topLevelItemCount() && allEvents->isVisible();++index) {
                auto item=allEvents->topLevelItem(index);
                if (!item->isHidden()) { openEvent(item->data(0,Qt::UserRole).toString()); break; }
            }
            return;
        }
        for (int i=0; i<maps->topLevelItemCount(); ++i) {
            auto item = maps->topLevelItem(i);
            if (!item->isHidden()) { maps->setCurrentItem(item); break; }
        }
    });
    return left;
}

QWidget *Editor::middle()
{
    auto mid = new QWidget;
    mid->setObjectName("middle");
    mid->setMinimumWidth(424);
    auto box = new QVBoxLayout(mid);
    box->setContentsMargins(4,4,4,4);
    box->setSpacing(4);
    auto minus = button(""); minus->setText("−");
    auto plus = button(""); plus->setText("+");
    zoomText = button("");
    zoomText->setText("200%");
    minus->setFixedWidth(32);
    plus->setFixedWidth(32);
    zoomText->setFixedWidth(64);
    bind(zoomText,"Fit to view","toolTip");
    calendarRow=row({calendarControls(),minus,zoomText,plus},3);
    box->addWidget(calendarRow);
    tools = new QButtonGroup(this);
    auto toolRow=drawBar;
    const QStringList names{"Inspect","Paint","Pick","Erase","Fill","Pan"};
    for (int i=0; i<names.size(); ++i) {
        auto b = button(names[i],names[i].toLower());
        b->setCheckable(true);
        tools->addButton(b,i);
        toolRow->addWidget(b);
    }
    tools->button(Canvas::Inspect)->setChecked(true);
    auto grid = new QCheckBox;
    grid->setObjectName("grid");
    grid->setChecked(true);
    bind(grid,"Grid");
    auto modes=overlayBar;
    overlay=new QButtonGroup(this);
    overlay->setObjectName("overlay");
    const QStringList overlays{"No overlay","Collision","Events","Water","All","Fishing areas"};
    for (int i=0;i<overlays.size();++i) {
        auto mode=button(overlays[i],"overlay"+number(i));
        mode->setCheckable(true);
        overlay->addButton(mode,i);
        modes->addWidget(mode);
    }
    modes=displayBar;
    showItems=new QCheckBox;
    showItems->setObjectName("showItems");
    showItems->setChecked(true);
    bind(showItems,"Field items");
    modes->addWidget(showItems);
    itemOverlay=new QButtonGroup(this);
    itemOverlay->setObjectName("itemOverlay");
    const QStringList itemModes{"Image only","Collision","Use"};
    for (int i=0;i<itemModes.size();++i) {
        auto mode=button(itemModes[i],"itemOverlay"+number(i));
        mode->setCheckable(true);
        itemOverlay->addButton(mode,i);
        modes->addWidget(mode);
        connect(showItems,&QCheckBox::toggled,mode,&QPushButton::setEnabled);
    }
    itemOverlay->button(0)->setChecked(true);
    connect(itemOverlay,&QButtonGroup::idToggled,this,[this](int id,bool on){
        if (on) canvas->setFieldMode(id);
    });
    modes->addSeparator();
    modes->addWidget(grid);
    showNpcs=new QCheckBox("NPC");
    showNpcs->setObjectName("showNpcs");
    showNpcs->setChecked(true);
    bind(showNpcs,"Possible route","toolTip");
    modes->addWidget(showNpcs);
    showRoutes=new QCheckBox;
    showRoutes->setObjectName("showRoutes");
    bind(showRoutes,"NPC paths");
    modes->addWidget(showRoutes);
    mainPlayer=new RoutePlayer(t,"walkMain");
    mainPlayer->setObjectName("mapPlayer");
    mainPlayer->hide();
    translations.append([this]{mainPlayer->translate();});
    connect(showRoutes,&QCheckBox::toggled,this,[this]{
        if (mainPlayer->hasPosition()) {
            if (groupFrame<0) renderOverview();
            mainPlayer->seekTo(mainPlayer->frame());
        }
        else updateNpcs();
    });
    connect(showNpcs,&QCheckBox::toggled,this,&Editor::updateNpcs);
    overlay->button(0)->setChecked(true);
    playbackRow=new QWidget;
    auto transport=new QHBoxLayout(playbackRow);
    transport->setContentsMargins(0,0,0,0);
    allNpcs=button("Clear selection","allNpcs");
    allNpcs->hide();
    connect(allNpcs,&QPushButton::clicked,this,&Editor::returnToGroup);
    transport->addWidget(allNpcs);
    groupStart=new QTimeEdit(QTime(6,0));
    groupStart->setObjectName("groupStart");
    groupStart->setDisplayFormat("HH:mm");
    groupStart->setKeyboardTracking(false);
    bind(groupStart,"Start time","toolTip");
    groupSpan=new QComboBox;
    groupSpan->setObjectName("groupSpan");
    for (int length:{10,30,60,180,1440}) groupSpan->addItem("",length);
    groupSpan->setCurrentIndex(2);
    translations.append([this]{
        for (int i=0;i<groupSpan->count();++i) {
            const int n=groupSpan->itemData(i).toInt();
            groupSpan->setItemText(i,n>=60?t("%1 h").arg(n/60):t("%1 min").arg(n));
        }
    });
    bind(groupSpan,"Game time range","toolTip");
    auto focus=button("Locate","locateGroup");
    connect(focus,&QPushButton::clicked,this,&Editor::focusGroup);
    groupRange=row({label("Group"),groupStart,groupSpan,focus});
    groupRange->hide();
    transport->addWidget(groupRange);
    transport->addWidget(mainPlayer,1);
    box->addWidget(playbackRow);
    auto changeRange=[this]{
        groupFrame=-1;
        updateNpcs();
        if (!mainPlayer->isHidden()) mainPlayer->seekTo(0);
    };
    connect(groupStart,&QTimeEdit::timeChanged,this,changeRange);
    connect(groupSpan,&QComboBox::currentIndexChanged,this,changeRange);
    view = new QScrollArea;
    view->setObjectName("canvasView");
    view->setAlignment(Qt::AlignCenter);
    canvas = new Canvas;
    canvas->setObjectName("canvas");
    view->setWidget(canvas);
    box->addWidget(view,1);
    sourcePanel=sourcePane();
    connect(grid,&QCheckBox::toggled,canvas,&Canvas::setGrid);
    canvas->setGrid(grid->isChecked());
    connect(tools,&QButtonGroup::idClicked,this,[this](int id){
        preferredTool=id;
        canvas->setTool(Canvas::Tool(id));
    });
    connect(plus,&QPushButton::clicked,this,[this]{zoom(canvas->scale()+1);});
    connect(minus,&QPushButton::clicked,this,[this]{zoom(canvas->scale()-1);});
    connect(zoomText,&QPushButton::clicked,this,[this]{zoom(0);});
    connect(canvas,&Canvas::requestZoom,this,[this](int delta,QPoint p){zoom(canvas->scale()+delta,p);});
    connect(canvas,&Canvas::requestPan,this,[this](QPoint delta){panTo(view,scrollPos(view)+delta);});
    connect(canvas,&Canvas::hovered,this,&Editor::updateInfo);
    connect(canvas,&Canvas::startEdit,this,[this]{
        painting=true;before.clear();strokeLayer=active();
        originalCount=project.map.attributes.size();
    });
    connect(canvas,&Canvas::applyTool,this,&Editor::apply);
    connect(canvas,&Canvas::finishEdit,this,&Editor::finish);
    return mid;
}

QWidget *Editor::sourcePane()
{
    auto pane = new QWidget;
    pane->setObjectName("sourcePanel");
    auto box = new QVBoxLayout(pane);
    box->setContentsMargins(4,3,4,3);
    box->setSpacing(3);
    sourceTitle=label("");
    sourceTitle->setObjectName("sourceTitle");
    sourceTitle->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    sourceTitle->setTextInteractionFlags(Qt::TextSelectableByMouse);
    external = button("Open externally","external");
    jumpBack = button("Previous jump","jumpBack");
    jumpBack->setEnabled(false);
    connect(jumpBack,&QPushButton::clicked,this,&Editor::back);
    sourceBack = button("Previous script","sourceBack");
    sourceBack->setEnabled(false);
    auto close = button(""); close->setText("×"); bind(close,"Hide panel","toolTip");
    auto undock=button(""); undock->setText("◱"); bind(undock,"Float or dock","toolTip");
    auto expand = expandScript = button("","expandScript");
    expand->setCheckable(true);
    expand->setText("↕");
    bind(expand,"Expand editor","toolTip");
    auto titleBar=scriptHeader=new QWidget;
    auto heading=new QHBoxLayout(titleBar);
    heading->setContentsMargins(6,2,3,2);
    heading->setSpacing(3);
    titleBar->setObjectName("scriptHeader");
    titleBar->setStyleSheet("#scriptHeader {background:#e7efeb}");
    scriptDock->setTitleBarWidget(titleBar);
    bottomTabs=new QTabBar;
    bottomTabs->setObjectName("bottomTabs");
    bottomTabs->addTab("");
    bottomTabs->addTab("");
    translations.append([this]{
        bottomTabs->setTabText(0,t("Script"));
        bottomTabs->setTabText(1,t("NPC schedule"));
    });
    heading->addWidget(bottomTabs);
    connect(bottomTabs,&QTabBar::currentChanged,this,[this](int index){
        if (index==1 && (bottomViews->count()==1 || bottomViews->widget(1)->property("map")!=project.map.name)) timeline();
        if (index==1 && bottomViews->count()==1) {
            bottomTabs->setCurrentIndex(0);
            status->setText(t("Select an NPC first"));
            return;
        }
        const int page=bottomTabs->currentIndex();
        workspace->setCorner(Qt::BottomLeftCorner,page?Qt::BottomDockWidgetArea:Qt::LeftDockWidgetArea);
        workspace->setCorner(Qt::BottomRightCorner,page?Qt::BottomDockWidgetArea:Qt::RightDockWidgetArea);
        if (page==1) mainPlayer->pause();
        bottomViews->setCurrentIndex(page);
        mapViews->setCurrentIndex(page);
        if (!page) if (auto play=bottomViews->findChild<QPushButton*>("timelinePlay")) play->setChecked(false);
        expandScript->setEnabled(!page);
        workspace->resizeDocks({scriptDock},{page?405:230},Qt::Vertical);
    });
    sourceTitle->setAttribute(Qt::WA_TransparentForMouseEvents);
    heading->addWidget(sourceTitle,1);
    for (auto control:{jumpBack,sourceBack,external,expand,undock,close}) heading->addWidget(control);
    connect(undock,&QPushButton::clicked,this,[this]{
        const bool floating=expandScript->isChecked() || !scriptDock->isFloating();
        setScriptExpanded(false);
        scriptDock->setFloating(floating);
        scriptDock->show();
        scriptDock->raise();
    });
    source = mary = new SourceEdit;
    regional = new SourceEdit;
    regional->setObjectName("regional");
    regional->setTextTable(true);
    regional->setMinimumHeight(92);
    source->setObjectName("source");
    source->setMinimumHeight(92);

    auto smaller=button(""); smaller->setText("−");
    auto larger=button(""); larger->setText("+");
    auto reset=button(""); reset->setText("100%");
    auto wrap=new QCheckBox;
    wrap->setObjectName("wrap");
    bind(wrap,"Wrap");
    wrap->setChecked(true);
    auto find=new QLineEdit;
    find->setObjectName("find");
    find->setClearButtonEnabled(true);
    bind(find,"Find","placeholderText");
    auto next=button(""); next->setText("↓");
    auto prev=button(""); prev->setText("↑");
    auto line=new QSpinBox;
    line->setObjectName("line");
    line->setMinimum(1);
    line->setMaximum(1);
    line->setKeyboardTracking(false);
    bind(line,"Line","toolTip");
    auto tools=row({smaller,reset,larger,wrap,find,prev,next,line},3);
    box->addWidget(tools);
    auto split=new QSplitter;
    split->setObjectName("scriptSplit");
    split->setChildrenCollapsible(false);
    split->addWidget(mary);
    split->addWidget(regional);
    split->setSizes({400,400});
    box->addWidget(split,1);
    connect(smaller,&QPushButton::clicked,this,[this]{source->scaleBy(-1);});
    connect(larger,&QPushButton::clicked,this,[this]{source->scaleBy(1);});
    connect(reset,&QPushButton::clicked,this,[this]{source->scaleBy(0);});
    connect(wrap,&QCheckBox::toggled,this,[this](bool on){
        for (auto editor:{mary,regional}) editor->setLineWrapMode(on?QPlainTextEdit::WidgetWidth:QPlainTextEdit::NoWrap);
    });
    connect(expand,&QPushButton::clicked,this,&Editor::setScriptExpanded);
    for (auto editor:{mary,regional}) {
        connect(editor,&SourceEdit::findRequested,this,[this,find]{
            if (source->textCursor().hasSelection()) find->setText(source->textCursor().selectedText());
            find->setFocus();
            find->selectAll();
        });
    }
    auto search=[this,find](bool reverse){
        if (source->search(find->text(),reverse)) source->setFocus();
        else status->setText(t("Text not found"));
    };
    for (auto editor:{mary,regional}) connect(editor,&SourceEdit::nextRequested,this,search);
    connect(find,&QLineEdit::returnPressed,this,[search]{search(false);});
    connect(next,&QPushButton::clicked,this,[search]{search(false);});
    connect(prev,&QPushButton::clicked,this,[search]{search(true);});
    auto syncLine=[this,line]{
        QSignalBlocker guard(line);
        line->setMaximum(source->blockCount());
        line->setValue(source->textCursor().blockNumber()+1);
    };
    for (auto editor:{mary,regional}) {
        connect(editor,&SourceEdit::lineRequested,this,[line]{line->setFocus();line->selectAll();});
        connect(editor,&QPlainTextEdit::cursorPositionChanged,this,syncLine);
        connect(editor,&QPlainTextEdit::blockCountChanged,this,syncLine);
    }
    connect(line,&QSpinBox::valueChanged,this,[this,line](int n){if (line->hasFocus()) source->goToLine(n);});
    connect(close,&QPushButton::clicked,this,[this]{
        setScriptExpanded(false);
        scriptDock->hide();
    });
    connect(external,&QPushButton::clicked,this,[this]{
        if (!source->toolTip().isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(source->toolTip()));
    });
    connect(sourceBack,&QPushButton::clicked,this,[this]{
        if (viewedScripts.size()<2 || !leaveSource()) return;
        viewedScripts.removeLast();
        displayScript(viewedScripts.last(),false);
    });
    connect(mary,&SourceEdit::follow,this,&Editor::followSymbol);
    connect(regional,&SourceEdit::followText,this,[this](const QString &name){
        // Use the live buffer. Skip comments, quoted strings and partial identifiers.
        static const QRegularExpression tokens(
            R"re(//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|(\b\w+\b))re");
        const auto body=mary->toPlainText();
        auto refs=tokens.globalMatch(body);
        QTextCursor target;
        const int start=mary->textCursor().selectionEnd();
        while (refs.hasNext()) {
            const auto match=refs.next();
            if (match.capturedView(1)!=name) continue;
            if (!target.isNull() && match.capturedStart()<start) continue;
            target=QTextCursor(mary->document());
            target.setPosition(int(match.capturedStart()));
            target.setPosition(int(match.capturedEnd()),QTextCursor::KeepAnchor);
            if (match.capturedStart()>=start) break;
        }
        if (target.isNull()) {
            status->setText(t("No script reference: %1").arg(name));
            return;
        }
        const auto token=SourceEdit::mapAtReference(body,target.selectionStart());
        if (!token.isEmpty()) {
            const auto layout=project.layoutForMap(token,date.season==3);
            const auto current=project.map.name;
            const bool same=project.mapSources.regular.contains(token)?project.mapSources.usesLayout(token,current):
                current==layout+"_winter" || current.startsWith(layout+"_upgrade_");
            if (!layout.isEmpty() && !same
                && !navigate(layout,true,true)) return;
        }
        mary->setTextCursor(target);
        mary->setFocus();
        mary->centerCursor();
        QTextEdit::ExtraSelection focus;
        focus.cursor=target;
        focus.format.setBackground(QColor("#ffdf7a"));
        mary->setExtraSelections({focus});
    });
    return pane;
}

bool Editor::leaveSource()
{
    if (!mary->modified() && !regional->modified()) return true;
    auto reply=QMessageBox::question(this,t("Unsaved changes"),
        t("Save changes to %1?").arg("FoMTScript + "+t("Game text")),
        QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
    if (reply==QMessageBox::Cancel) return false;
    try {
        for (auto editor:{mary,regional}) {
            if (reply==QMessageBox::Save) editor->save();
            else editor->openFile({},{});
        }
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
        return false;
    }
    return true;
}

void Editor::editActions()
{
    undoButton->setEnabled(source->hasFocus()?source->document()->isUndoAvailable():
        edits.canUndo() ? (!previewing || dynamic_cast<const FieldStroke*>(edits.command(edits.index()-1)))
                        : !smallerLayout.isEmpty());
    redoButton->setEnabled(source->hasFocus()?source->document()->isRedoAvailable():
        edits.canRedo() ? (!previewing || dynamic_cast<const FieldStroke*>(edits.command(edits.index())))
                        : !largerLayout.isEmpty());
}

QWidget *Editor::inspector()
{
    auto right = new QWidget;
    right->setObjectName("right");
    right->setMinimumWidth(286);
    auto box = new QVBoxLayout(right);
    box->setContentsMargins(5,4,5,4);
    box->setSpacing(4);
    layer = new QButtonGroup(this);
    layer->setObjectName("layer");
    auto editRow=new QHBoxLayout;
    editRow->setSpacing(3);
    editRow->addWidget(label("Active layer"));
    const QStringList names{"Ground","Middle","Top","Terrain"};
    for (int i=0;i<4;++i) {
        auto b=button(i==3?"Terrain":"","layer"+number(i));
        if (i<3) b->setText("BG"+number(3-i));
        bind(b,names.at(i),"toolTip");
        b->setCheckable(true);
        layer->addButton(b,i);
        editRow->addWidget(b);
    }
    layer->button(0)->setChecked(true);
    box->addLayout(editRow);
    palette = new QComboBox; palette->setObjectName("palette");
    choices(palette,{"Day","Night"});
    for (int i=0; i<3; ++i) {
        visible[i]=new QCheckBox("BG"+number(3-i));
        visible[i]->setObjectName("visible"+number(i));
        connect(visible[i],&QCheckBox::toggled,this,[this,i](bool on){preferredVisibility[i]=on;});
    }
    box->addWidget(row({label("Visible"),visible[0],visible[1],visible[2],nullptr,palette},4));
    selected = label("");
    selected->setObjectName("caption");
    box->addWidget(selected);
    auto tileBox=box;
    bank = new QComboBox;
    bank->setObjectName("bank");
    for (int i=1; i<=15; ++i) bank->addItem(number(i),i);
    flipX = new QCheckBox; bind(flipX,"Flip H"); flipX->setObjectName("flipX");
    flipY = new QCheckBox; bind(flipY,"Flip V"); flipY->setObjectName("flipY");
    tileMode=new QComboBox;
    tileMode->setObjectName("tileMode");
    choices(tileMode,{"4×4","Tiles","2×2","Components"});
    tileMode->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    tileBox->addWidget(row({tileMode,bank,nullptr,flipX,flipY}));
    connect(tileMode,&QComboBox::currentIndexChanged,this,[this]{
        stamp.clear();
        updateBrush();
    });
    brushInfo = label("");
    tileBox->addWidget(brushInfo);
    sheet = new QScrollArea;
    sheet->setAlignment(Qt::AlignHCenter|Qt::AlignTop);
    atlas = new Canvas;
    atlas->setObjectName("atlas");
    atlas->setScale(2);
    atlas->setGrid(true);
    sheet->setWidget(atlas);
    tileBox->addWidget(sheet,1);
    assetInfo = label("");
    assetInfo->setWordWrap(false);
    assetInfo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    tileBox->addWidget(assetInfo);
    auto eventPage = new QWidget;
    auto eventBox = new QVBoxLayout(eventPage);
    eventBox->setContentsMargins(5,4,5,4);
    eventBox->setSpacing(4);
    terrain = new QComboBox(eventPage); terrain->setObjectName("terrain");
    terrain->hide();
    terrain->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    setEvent=button("Set event","setEvent");
    connect(setEvent,&QPushButton::clicked,this,&Editor::configureEvent);
    auto unlink=button("Unbind","unbindRow");
    connect(unlink,&QPushButton::clicked,this,[this]{unbindEvent(false);});
    eventBox->addWidget(row({label("Terrain brush"),nullptr,unlink,setEvent}));
    isolateTerrain=new QCheckBox;
    isolateTerrain->setObjectName("isolateTerrain");
    translations.append([this]{isolateTerrain->setText(t("Only selected index"));});
    addAttribute=button("+","addAttribute");
    deleteAttribute=button("−","deleteAttribute");
    translations.append([this]{
        addAttribute->setToolTip(t("Add attribute"));
        deleteAttribute->setToolTip(t("Delete attribute"));
    });
    showIndices=new QCheckBox;
    showIndices->setObjectName("showIndices");
    translations.append([this]{showIndices->setText(t("Indices"));});
    connect(showIndices,&QCheckBox::toggled,this,[this]{updateMarks();});
    connect(showIndices,&QCheckBox::clicked,this,[this]{showIndices->setProperty("chosen",true);});
    eventBox->addWidget(row({isolateTerrain,showIndices,nullptr,addAttribute,deleteAttribute},3));
    terrainAction=new QComboBox;
    terrainAction->setObjectName("terrainAction");
    terrainScript=new QComboBox;
    terrainScript->setObjectName("terrainScript");
    terrainScript->setEditable(true);
    terrainScript->setInsertPolicy(QComboBox::NoInsert);
    terrainScript->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    terrainScript->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    terrainScript->hide();
    translations.append([this]{
        QSignalBlocker guard(terrainAction);
        int old=qMax(0,terrainAction->currentIndex());
        terrainAction->clear();
        terrainAction->addItem(t("By index"));
        for (auto key:{"Blocked","Water","Step","Use"}) {
            terrainAction->addItem("+ "+t(key));
            terrainAction->addItem("− "+t(key));
        }
        terrainAction->setCurrentIndex(old);
        terrainScript->lineEdit()->setPlaceholderText(t("Search scripts"));
    });
    auto brushRow=new QHBoxLayout;
    brushRow->addWidget(terrainAction);
    brushRow->addWidget(terrainScript,1);
    eventBox->addLayout(brushRow);
    connect(terrainAction,&QComboBox::currentIndexChanged,this,[this](int mode){
        terrainScript->setVisible(mode==5 || mode==7);
    });
    connect(terrainAction,&QComboBox::activated,this,[this](int mode){
        isolateTerrain->setChecked(false);
        stamp.clear();
        layer->button(3)->setChecked(true);
        canvas->setStamp({1,1});
        tools->button(Canvas::Paint)->click();
        if (mode>0) overlay->button(mode<=2?1:mode<=4?3:2)->setChecked(true);
        if (mode==5 || mode==7) {terrainScript->setFocus();terrainScript->showPopup();}
    });
    connect(isolateTerrain,&QCheckBox::toggled,this,[this]{updateMarks();});
    connect(terrain,&QComboBox::currentIndexChanged,this,&Editor::refreshAttributeSelection);
    connect(addAttribute,&QPushButton::clicked,this,[this]{
        auto next=project.map;
        if (previewing || next.attributes.isEmpty() || next.attributes.size()>=256) return;
        next.attributes.append(Terrain{});
        changeAttributes(next,next.attributes.size()-1);
    });
    connect(deleteAttribute,&QPushButton::clicked,this,[this]{
        auto next=project.map;
        int i=terrain->currentIndex();
        if (previewing || !next.removeAttribute(i)) return;
        if (QMessageBox::question(this,t("Delete attribute"),
            t("Delete #%1? Its cells will use #0. Higher indices will shift down across all shared layouts and regions.").arg(i)
            +"\n"+project.users(next.terrain).join(", "),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes)
            changeAttributes(next,0);
    });
    terrainKeys=new QWidget;
    auto keys=new QGridLayout(terrainKeys);
    keys->setContentsMargins(0,0,0,0);
    keys->setSpacing(2);
    auto scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(terrainKeys);
    scroll->setObjectName("attributeScroll");
    scroll->setMinimumHeight(fontMetrics().height()*5);
    keys->setAlignment(Qt::AlignTop);
    eventBox->addWidget(scroll,3);
    eventInfo = label("");
    eventInfo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    eventInfo->setWordWrap(true);
    eventBox->addWidget(eventInfo);
    events = new QTreeWidget; events->setObjectName("events");
    events->setMinimumHeight(fontMetrics().height()*3);
    events->setColumnCount(2);
    events->setRootIsDecorated(false);
    events->setColumnWidth(0,76);
    eventBox->addWidget(events,1);
    eventsDock->setWidget(eventPage);
    connect(sceneList,&QTreeWidget::currentItemChanged,this,&Editor::describeScene);
    connect(sceneList,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item){
        const auto patch=scenes.patches.value(sceneList->indexOfTopLevelItem(item));
        if (patch.door.isEmpty() && patch.placement.isEmpty()) return;
        for (const auto &attr:patch.dictionary)
            if (!attr.interact.isEmpty()) { displayScript(attr.interact); return; }
        for (const auto &attr:patch.dictionary)
            if (!attr.step.isEmpty()) { displayScript(attr.step); return; }
    });
    sceneList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(sceneList,&QTreeWidget::customContextMenuRequested,this,[this](QPoint point){
        const auto patch=scenes.patches.value(sceneList->indexOfTopLevelItem(sceneList->itemAt(point)));
        if (patch.door.isEmpty() && patch.placement.isEmpty()) return;
        QMenu menu(this);
        QSet<QString> listed;
        for (const auto &attr:patch.dictionary) for (const auto &s:{attr.interact,attr.step}) {
            if (s.isEmpty() || listed.contains(s)) continue;
            listed.insert(s);
            menu.addAction(t("Script")+" · "+s,this,[this,s]{displayScript(s);});
        }
        const auto title=patch.placement.isEmpty()?t("Move door overlay"):t("Move scene");
        auto move=menu.addAction(title);
        move->setEnabled((project.doors.contains(patch.door) || !patch.placement.isEmpty()) && !saveButton->isEnabled() && !painting);
        QAction *flip=nullptr;
        for (const auto &file:patch.layerFiles) {
            if (file.isEmpty() || patch.placement.isEmpty()) continue;
            flip=menu.addAction(t("Flip scene tile"));
            flip->setEnabled(move->isEnabled());
            break;
        }
        QAction *terrain=nullptr;
        if (!patch.terrainFile.isEmpty()) {
            terrain=menu.addAction(t("Edit scene terrain"));
            terrain->setEnabled(move->isEnabled());
        }
        auto chosen=menu.exec(sceneList->viewport()->mapToGlobal(point));
        if (chosen && chosen==terrain) {
            QDialog dialog(this);
            dialog.setWindowTitle(terrain->text());
            QFormLayout form(&dialog);
            QStringList users;
            for (const auto &list:project.fixedScenes)
                for (const auto &other:list)
                    if (other.terrainFile==patch.terrainFile) users<<other.symbol;
            form.addRow(new QLabel(patch.terrainFile+"\n"+users.join("\n")));
            form.addRow(new QLabel(t("Coordinates start at the scene origin. All uses of this file will change.")));
            QSpinBox x,y;
            x.setRange(0,patch.area.width()-1);
            y.setRange(0,patch.area.height()-1);
            form.addRow("X",&x);
            form.addRow("Y",&y);
            QComboBox attr,step,use;
            QCheckBox blocked(t("Blocked")),water(t("Water"));
            for (auto box:{&step,&use}) {
                box->addItem("");
                box->addItems(project.scripts());
                box->setEditable(true);
                box->setInsertPolicy(QComboBox::NoInsert);
                box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
                box->setMinimumContentsLength(40);
            }
            for (int i=0;i<patch.dictionary.size();++i) attr.addItem(QString::number(i));
            form.addRow(t("Terrain"),&attr);
            form.addRow(&blocked,&water);
            form.addRow(t("Step"),&step);
            form.addRow(t("Use"),&use);
            auto fill=[&]{
                const auto a=patch.dictionary.at(attr.currentIndex());
                blocked.setChecked(a.blocked);
                water.setChecked(a.water);
                step.setCurrentText(a.step);
                use.setCurrentText(a.interact);
            };
            auto select=[&]{
                attr.setCurrentIndex(patch.grid.at(y.value()*patch.area.width()+x.value()));
                fill();
            };
            connect(&attr,&QComboBox::currentIndexChanged,&dialog,fill);
            connect(&x,&QSpinBox::valueChanged,&dialog,select);
            connect(&y,&QSpinBox::valueChanged,&dialog,select);
            select();
            QDialogButtonBox buttons(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
            form.addRow(&buttons);
            connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
            connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            if (dialog.exec()) try {
                project.setSceneTerrain(patch.placement,patch.symbol,{x.value(),y.value()},
                    {blocked.isChecked(),water.isChecked(),step.currentText(),use.currentText()});
                rescan();
            } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
            return;
        }
        if (chosen && chosen==flip) {
            QDialog dialog(this);
            dialog.setWindowTitle(t("Flip scene tile"));
            QFormLayout form(&dialog);
            QComboBox layer;
            for (int z=0;z<3;++z)
                if (!patch.layerFiles[z].isEmpty()) layer.addItem(QString::number(z)+" · "+patch.layerFiles[z],z);
            form.addRow(&layer);
            QSpinBox x,y;
            x.setRange(0,patch.area.width()-1);
            y.setRange(0,patch.area.height()-1);
            if (patch.area.contains(canvas->selected())) {
                x.setValue(canvas->selected().x()-patch.area.x());
                y.setValue(canvas->selected().y()-patch.area.y());
            }
            form.addRow("X",&x);
            form.addRow("Y",&y);
            QCheckBox h(t("Flip H")),v(t("Flip V"));
            h.setChecked(true);
            form.addRow(&h,&v);
            form.addRow(new QLabel(t("Coordinates start at the scene origin. All uses of this file will change.")));
            QDialogButtonBox buttons(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
            form.addRow(&buttons);
            connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
            connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
            if (dialog.exec() && (h.isChecked() || v.isChecked())) try {
                project.flipSceneCell(patch.placement,patch.symbol,layer.currentData().toInt(),
                                      {x.value(),y.value()},h.isChecked(),v.isChecked());
                rescan();
            } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
            return;
        }
        if (chosen!=move) return;
        QDialog dialog(this);
        dialog.setWindowTitle(title);
        QFormLayout form(&dialog);
        QSpinBox x,y;
        x.setRange(0,qMin(255,project.map.width-patch.area.width()));
        y.setRange(0,qMin(255,project.map.height-patch.area.height()));
        x.setValue(patch.area.x());
        y.setValue(patch.area.y());
        form.addRow("X",&x);
        form.addRow("Y",&y);
        form.addRow(new QLabel(t("Only the overlay moves. Check base terrain and return scripts separately.")));
        QDialogButtonBox buttons(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
        form.addRow(&buttons);
        connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if (!dialog.exec() || !canLeave()) return;
        const QPoint origin(x.value(),y.value());
        if (origin==patch.area.topLeft()) return;
        try {
            if (!patch.placement.isEmpty()) project.moveScene(patch.placement,origin);
            else project.moveDoor(patch.door,origin);
            rescan();
            centerAt(origin);
        } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
    });
    connect(sceneList,&QTreeWidget::itemChanged,this,[this](QTreeWidgetItem *item) {
        QSignalBlocker guard(sceneList);
        const int i=sceneList->indexOfTopLevelItem(item);
        if (i<0) return;
        const auto &patch=scenes.patches.at(i);
        if (item->checkState(0)==Qt::Checked) {
            for (int j=0;j<scenes.patches.size();++j)
                if (i!=j && (scenes.patches[j].group==patch.group ||
                    (!patch.placement.isEmpty() && patch.placement==scenes.patches[j].placement)))
                    sceneList->topLevelItem(j)->setCheckState(0,Qt::Unchecked);
        }
        sceneList->setCurrentItem(item);
        describeScene();
        rememberScenes();
        previewScenes();
        centerAt(patch.area.center());
    });
    connect(baseButton,&QPushButton::clicked,this,[this]{
        QSignalBlocker guard(sceneList);
        for (int i=0;i<sceneList->topLevelItemCount();++i)
            sceneList->topLevelItem(i)->setCheckState(0,Qt::Unchecked);
        rememberScenes();
        previewScenes();
    });
    translations.append([this]{
        sceneList->setHeaderLabels({t("Progress"),t("State")});
        events->setHeaderLabels({t("Trigger"),t("Script")});
    });
    scripts = new QComboBox;
    scripts->setObjectName("scripts");
    scripts->setEditable(true);
    scripts->setInsertPolicy(QComboBox::NoInsert);
    scripts->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    scripts->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    scripts->completer()->setFilterMode(Qt::MatchContains);
    scripts->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    bind(scripts->lineEdit(),"Search scripts","placeholderText");
    auto show = button("View","viewScript");
    eventBox->addWidget(row({scripts,show}));
    connect(show,&QPushButton::clicked,this,[this]{displayScript(scripts->currentText());});
    connect(scripts->lineEdit(),&QLineEdit::returnPressed,show,&QPushButton::click);
    connect(events,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *it){
        events->setCurrentItem(it);
        const int i = it->data(0,Qt::UserRole).toInt();
        const auto name = it->data(1,Qt::UserRole).toString();
        QPoint pos(i%project.map.width,i/project.map.width);
        displayScript(name);
        inspect(pos);
        centerAt(pos);
    });
    connect(events,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem *it){
        const int i = it->data(0,Qt::UserRole).toInt();
        QPoint pos(i%project.map.width,i/project.map.width);
        inspect(pos);
        centerAt(pos);
        scripts->setCurrentText(it->data(1,Qt::UserRole).toString());
    });
    connect(layer,&QButtonGroup::idToggled,this,[this](int id,bool checked){
        if (!checked) return;
        preferredLayer=id;
        updateLayer();
    });
    connect(layer,&QButtonGroup::idClicked,this,[this](int id){preferredLayer=id;});
    connect(terrain,&QComboBox::activated,this,[this]{
        terrainAction->setCurrentIndex(0);
        stamp.clear();
        layer->button(3)->setChecked(true);
        canvas->setStamp({1,1});
        tools->button(Canvas::Paint)->click();
    });
    connect(palette,&QComboBox::currentIndexChanged,this,[this]{updateFieldItems(); updateBrush();});
    connect(overlay,&QButtonGroup::idClicked,this,[this]{isolateTerrain->setChecked(false);});
    connect(overlay,&QButtonGroup::idToggled,this,[this](int,bool on){if (on) updateMarks();});
    auto resetStamp=[this]{stamp.clear();updateBrush();};
    connect(bank,&QComboBox::currentIndexChanged,this,resetStamp);
    for (auto b : {flipX,flipY}) connect(b,&QCheckBox::toggled,this,resetStamp);
    for (auto b : visible) connect(b,&QCheckBox::toggled,this,&Editor::render);
    atlas->setTool(Canvas::Pick);
    connect(atlas,&Canvas::picked,this,[this](QRect area){pickArea(area,false);});
    connect(atlas,&Canvas::requestPan,this,[this](QPoint delta){panTo(sheet,scrollPos(sheet)+delta);});
    connect(atlas,&Canvas::requestZoom,this,[this](int delta,QPoint){
        atlas->setScale(atlas->scale()+delta);
        editorSettings().setValue("ui/atlasScale",atlas->scale());
    });
    connect(canvas,&Canvas::picked,this,[this](QRect area){pickArea(area,true);});
    connect(canvas,&Canvas::activated,this,[this](QPoint cell){
        if (!canvas->inBounds(cell) || displayed().grid.isEmpty()) return;
        const auto attr=displayed().attributes.at(displayed().grid.at(cell.y()*displayed().width+cell.x()));
        auto symbol=attr.step.isEmpty()?attr.interact:attr.step;
        if (symbol.isEmpty()) return;
        const auto targets=project.destinations.value(symbol);
        if (targets.size()==1) navigate(project.seasonalLayout(targets.first(),date.season==3));
        else displayScript(symbol);
    });
    return right;
}

void Editor::translate()
{
    t.set(languageBox->currentData().toString());
    localizationBox->setItemText(0,t("Follow region"));
    for (const auto &fn : translations) fn();
    updateGameNames();
    updateBackActions();
    listScenes();
    updateFieldItems();
    if (project.map.name.isEmpty()) {
        status->setText(t("Open a FoMT source folder to begin."));
        return;
    }
    for (int i=0;i<maps->topLevelItemCount();++i) {
        auto item=maps->topLevelItem(i);
        item->setText(1,gameNames.layout(item->data(1,Qt::UserRole).toString(),t));
    }
    mapTitle->setText(gameNames.layout(project.map.name,t)+(previewing?"  ·  "+t("Preview"):""));
    updateMaps();
    updateEvents();
    issues->setText(t("Source checks")+" · "+number(project.warnings.size()));
    updateInfo(canvas->selected());
    updateBrush();
    updateDirty();
}

void Editor::chooseProject()
{
    const auto dir = QFileDialog::getExistingDirectory(this,t("Open project"),project.root);
    if (!dir.isEmpty()) openProject(dir,regionBox->currentText().toLower());
}

bool Editor::openProject(const QString &folder,const QString &region,const QString &map,const QString &localization)
{
    if (!project.root.isEmpty() && QDir(folder).canonicalPath()==project.root
        && (region.toLower()!=project.region || localization!=project.localization)
        && (map.isEmpty() || map==project.map.name))
        return switchRegion(region.toLower(),localization);
    if (!canLeave()) return false;
    try {
        Project p;
        p.open(folder,region,localization);
        p.load(map.isEmpty() ? p.names.value(0) : map);
        clearTimeline();
        project = std::move(p);
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
        return false;
    }
    recordProject();
    QSignalBlocker guard(regionBox);
    regionBox->clear();
    for (const auto &code:project.regions) regionBox->addItem(code.toUpper());
    regionBox->setCurrentText(project.region.toUpper());
    choicesByMap.clear();
    baseline={};
    refresh(true);
    return true;
}

void Editor::rescan()
{
    if (project.root.isEmpty()) { chooseProject(); return; }
    switchRegion(project.region,project.localization);
}

bool Editor::switchRegion(const QString &region,const QString &localization)
{
    if (!canLeave()) return false;
    // Capture identifiers before any list or document is rebuilt. UI labels and row
    // offsets are deliberately excluded from the identity of an event or scene.
    const QString name=project.map.name;
    const auto event=eventKey();
    const auto route=routes->currentItem()?routes->currentItem()->data(0,Qt::UserRole+11).toString():QString();
    const auto scriptHistory=viewedScripts;
    const auto script=scripts->currentText();
    const bool reading=!scriptHistory.isEmpty();
    if (focusWidget()==mary || focusWidget()==regional) source=static_cast<SourceEdit*>(focusWidget());
    const int page=source==regional;
    const auto other=(page?mary:regional)->position(!page);
    const auto location=(pendingCursor==source->textCursor().position() && !source->modified())
        ? pendingPosition : source->position(page==1);
    const auto filter=search->text();
    const auto point=canvas->selected();
    const auto scroll=scrollPos(view);
    const auto mapsOffset=maps->verticalScrollBar()->value();
    const auto eventOffset=allEvents->verticalScrollBar()->value();
    const auto catalogSymbol=allEvents->currentItem()
        ? allEvents->currentItem()->data(0,Qt::UserRole).toString() : QString();
    auto links=findChild<QComboBox*>("eventLinks");
    const auto linkTarget=links->currentData();
    const int sceneIndex=sceneList->indexOfTopLevelItem(sceneList->currentItem());
    const auto focusedScene=sceneIndex>=0?scenes.patches[sceneIndex].key():QString();
    const auto prior=history;
    Project next;
    try {
        next.open(project.root,region,localization);
        next.load(next.names.contains(name)?name:next.names.first());
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
        return false;
    }
    clearTimeline();
    project=std::move(next);
    const QSignalBlocker regionGuard(regionBox);
    regionBox->setCurrentText(project.region.toUpper());
    recordProject();
    refresh(true);
    QStringList notices;
    for (const auto &place:prior)
        if (project.names.contains(place.map)) history.append(place);
    updateBackActions();
    if (project.map.name==name) {
        search->setText(filter);
        if (!route.isEmpty()) {
            for (int i=0;i<routes->topLevelItemCount();++i) {
                auto item=routes->topLevelItem(i);
                if (item->data(0,Qt::UserRole+11).toString()==route) { routes->setCurrentItem(item); break; }
            }
            updateNpcs();
        }
        maps->verticalScrollBar()->setValue(mapsOffset);
        if (!catalogSymbol.isEmpty()) {
            for (int i=0;i<allEvents->topLevelItemCount();++i) {
                auto item=allEvents->topLevelItem(i);
                if (item->data(0,Qt::UserRole).toString()!=catalogSymbol) continue;
                allEvents->setCurrentItem(item);
                updateEventLinks(catalogSymbol);
                const int index=links->findData(linkTarget);
                if (index>=0) links->setCurrentIndex(index);
                break;
            }
        }
        allEvents->verticalScrollBar()->setValue(eventOffset);
        QStringList unmatched=choicesByMap.value(name);
        for (int i=0;i<scenes.patches.size();++i) {
            const auto symbol=scenes.patches[i].key();
            unmatched.removeAll(symbol);
            if (symbol==focusedScene) sceneList->setCurrentItem(sceneList->topLevelItem(i));
        }
        if (!unmatched.isEmpty()) notices<<t("Missing scene: %1").arg(unmatched.join(", "));
        inspect(point);
        events->setCurrentItem(nullptr);
        missingEvent=event;
        updateEvents();
        if (!missingEvent.isEmpty()) notices<<t("Missing event: %1").arg(event.section('/',1));
    } else notices<<t("Layout removed")+" "+name;

    if (reading) {
        viewedScripts=scriptHistory;
        updateBackActions();

        source=page?regional:mary;
        readSource();
        (page?mary:regional)->restore(other);
        const auto result=source->restore(location);
        if (result!=SourceEdit::Exact) {
            pendingCursor=source->textCursor().position();
            pendingPosition=location;
            if (result==SourceEdit::MissingFile)
                notices<<t("No source for this region")+" · "+viewedScripts.last();
            if (result==SourceEdit::MissingVariable)
                notices<<t("Missing text: %1").arg(location.variable);
            if (result==SourceEdit::MissingPage)
                notices<<t("Page %1 missing in %2. Showing the last page.").arg(location.page+1).arg(location.variable);
        }
    }
    if (!script.isEmpty()) scripts->setCurrentText(script);
    if (project.map.name==name) panTo(view,scroll);
    if (!notices.isEmpty()) {
        const auto message=notices.join("  ·  ");
        statusBar()->showMessage(message,15000);
        issues->setVisible(true);
        project.warnings.append(notices);
        issues->setText(t("Source checks")+" · "+number(project.warnings.size()));
    } else {
        statusBar()->clearMessage();
        status->setText(t("%1 layouts · %2 scripts").arg(project.names.size()).arg(project.scripts().size()));
    }
    return true;
}

bool Editor::navigate(const QString &name, bool remember,bool keepScript)
{
    if (name==project.map.name) return true;
    keepScript=keepScript && !viewedScripts.isEmpty();
    if (!canLeave(keepScript)) return false;
    try {
        Project next = project;
        next.load(name);
        if (remember) history.append({project.map.name,canvas->selected(),scrollPos(view),
            viewedScripts.value(viewedScripts.size()-1),
            int(source==regional),source->textCursor().position(),canvas->scale(),keepScript});
        project = std::move(next);
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
        return false;
    }
    const bool day=bottomTabs->currentIndex()==1;
    if (day) clearTimeline();
    refresh(false,keepScript);
    if (day) bottomTabs->setCurrentIndex(1);
    return true;
}

void Editor::updateBackActions()
{
    const auto map=history.isEmpty()?QString():history.last().map;
    for (auto button:{backButton,jumpBack}) {
        button->setEnabled(!map.isEmpty());
        button->setToolTip(map.isEmpty()?QString():gameNames.layout(map,t)+"  ·  "+map+"  (Alt+←)");
    }
    const bool previous=viewedScripts.size()>1;
    sourceBack->setEnabled(previous);
    sourceBack->setToolTip(previous?viewedScripts.at(viewedScripts.size()-2):QString());
}

void Editor::back()
{
    if (history.isEmpty()) return;
    const Place place = history.last();
    const bool keep=place.fromScript && !viewedScripts.isEmpty() && viewedScripts.last()==place.script;
    if (!navigate(place.map,false,keep)) return;
    history.removeLast();
    search->clear();
    updateBackActions();
    if (!place.script.isEmpty() && project.scripts().contains(place.script)) {
        if (!keep) displayScript(place.script);
        activateSource(place.page?regional:mary);
        source->setFocus();
        auto cursor=source->textCursor();
        cursor.setPosition(qMin(place.cursor,source->document()->characterCount()-1));
        source->setTextCursor(cursor);
    }
    zoom(place.scale);
    inspect(place.cell);
    panTo(view,place.offset);
}

void Editor::refresh(bool newProject,bool keepScript)
{
    if (newProject) {
        const QSignalBlocker guard(localizationBox);
        localizationBox->clear();
        localizationBox->addItem(t("Follow region"),QString());
        for (const auto &code:project.localizations)
            localizationBox->addItem(code,code);
        localizationBox->setCurrentIndex(localizationBox->findData(project.localization));
        localizationBox->setToolTip("text/"+project.textDirectory()+"/script/");
        localizationBox->setEnabled(true);
    }
    events->clear();
    missingEvent.clear();
    pendingCursor=-1;
    previewing=false;
    preview={};
    canvas->setImage({},true);
    scenes=Scenes::read(project);
    loadScenes();
    if (newProject) {
        actors.load(project.root);
        gameNames.load(project);
        updateGameNames();
        fieldIcons.load(project.root);
    }
    findChild<QPushButton*>("locationLayouts")->setVisible(!project.mapSources.locations.isEmpty());
    // Explicitly opening a seasonal layout must keep the calendar consistent.
    if (date.season>=0) {
        int desired=date.season;
        if (project.seasonalLayout(project.map.name,false)!=project.map.name) desired=3;
        else if (date.season==3 && project.seasonalLayout(project.map.name,true)!=project.map.name) desired=0;
        date.season=desired;
    }
    refreshCalendar();
    prepareSeason();
    loadRoutes();
    findChild<QTabWidget*>("catalog")->setTabVisible(2,project.schedules.isEmpty());
    loadFieldItems();
    for (const auto &symbol:scenes.unavailable) {
        const QString warning="Unresolved patch: "+symbol;
        if (!project.warnings.contains(warning)) project.warnings.append(warning);
    }
    {
        QSignalBlocker guard(sceneList);
        sceneList->clear();
    }
    listScenes();
    // Only the first visit uses the game's initial upgrade levels. An explicitly
    // empty selection means "base only" and must survive reloads and region changes.
    {
        QSignalBlocker guard(sceneList);
        const auto &name=project.map.name;
        const auto selection=editorSettings().value("selected/"+localKey());
        if (!choicesByMap.contains(name) && selection.isValid())
            choicesByMap.insert(name,selection.toStringList());
        const bool first=!choicesByMap.contains(name);
        for (int i=0;i<scenes.patches.size();++i) {
            const auto &patch=scenes.patches[i];
            bool on=first ? ((name=="farm" || name=="farm_winter") && patch.label=="Level 0")
                          : choicesByMap.value(name).contains(patch.key());
            if (date.season>=0 && (patch.group=="Season" || patch.group=="Parasols"))
                on=patch.label==QStringList{"Spring","Summer","Fall","Winter"}.at(date.season);
            sceneList->topLevelItem(i)->setCheckState(0,on?Qt::Checked:Qt::Unchecked);
        }
        if (first) rememberScenes();
    }
    findChild<QWidget*>("emptyProject")->hide();
    pages->show();
    if (!layoutLoaded) loadLayout();
    syncMenus();
    findChild<QPushButton*>("reload")->setEnabled(true);
    issues->setText(t("Source checks")+" · "+number(project.warnings.size()));
    issues->setVisible(!project.warnings.isEmpty());
    const auto &m = project.map;
    if (newProject) {
        history.clear();
        QSignalBlocker guard(maps);
        maps->clear();
        search->clear();
        for (int i=0; i<project.names.size(); ++i) {
            QString name = project.names[i];
            auto it = new QTreeWidgetItem(maps,{number(i).rightJustified(2,'0'),gameNames.layout(name,t)});
            it->setData(1,Qt::UserRole,name);
            it->setForeground(0,QColor("#759289"));
            it->setToolTip(1,name);
        }
        scripts->clear();
        scripts->addItems(project.scripts());
        findChild<QComboBox*>("eventLinks")->clear();
        allEvents->clear();
        for (const auto &symbol:project.scripts()) {
            auto item=new QTreeWidgetItem(allEvents,{shortScript(symbol)});
            item->setData(0,Qt::UserRole,symbol);
            item->setToolTip(0,symbol+"\n"+(project.eventMaps.value(symbol)+project.eventSites.value(symbol)).join("\n"));
        }
    }
    if (!keepScript) {
        scripts->setCurrentIndex(-1);
        scripts->lineEdit()->clear();
        for (auto editor:{mary,regional}) {
            editor->openFile({},{});
            editor->setToolTip({});
        }
        sourceBack->setEnabled(false);
        external->setEnabled(false);
        viewedScripts.clear();
        activateSource(mary);
    }
    view->show();
    updateBackActions();
    selectMap();
    updateMaps();
    mapTitle->setText(gameNames.layout(m.name,t));
    mapTitle->setToolTip(m.name);
    sizeInfo->setText(number(m.width)+" × "+number(m.height));
    const auto componentScroll=scrollPos(sheet);
    const bool sameSheet=baseline.tiles==m.tiles && baseline.tileCount==m.tileCount;
    if (!sameSheet || stampLayer<0) {
        stamp.clear();
        atlas->select({-1,-1});
    }
    if (!sameSheet) brush=0;
    if (baseline.terrain!=m.terrain) {
        QSignalBlocker guard(terrain);
        terrain->setCurrentIndex(-1);
        isolateTerrain->setChecked(false);
    }
    baseline = m;
    smallerLayout=project.extensionTarget(false);
    largerLayout=project.extensionTarget(true);
    edits.clear();
    editActions();
    updateDirty();
    for (int i=0; i<3; ++i) {
        QSignalBlocker guard(visible[i]);
        const bool present = !m.layers.value(i).isEmpty();
        visible[i]->setChecked(present && preferredVisibility[i]);
        visible[i]->setEnabled(present);
        visible[i]->setToolTip(m.layers.value(i));
        layer->button(i)->setEnabled(present);
    }
    layer->button(3)->setEnabled(!m.grid.isEmpty());
    {
        QSignalBlocker guard(layer);
        auto target=layer->button(preferredLayer);
        if (!target->isEnabled()) {
            for (auto candidate:layer->buttons())
                if (candidate->isEnabled()) { target=candidate; break; }
        }
        target->setChecked(true);
    }
    if (stampLayer!=active()) stamp.clear();
    previewScenes();
    zoom(canvas->scale());
    panTo(view,{0,0});
    panTo(sheet,sameSheet?componentScroll:QPoint());
    updateInfo({-1,-1});
    if (keepScript) {
        updateNpcReferences();
        activateSource(source);
        return;
    }
    for (int index=0;index<events->topLevelItemCount();++index) {
        auto item=events->topLevelItem(index);
        const auto symbol=item->data(1,Qt::UserRole).toString();
        if (!project.scripts().contains(symbol)) continue;
        events->setCurrentItem(item);
        QScopedValueRollback<bool> automatic(autoScript,true);
        displayScript(symbol);
        canvas->setFocus();
        break;
    }
}

void Editor::selectMap()
{
    QSignalBlocker guard(maps);
    auto it = maps->topLevelItem(project.names.indexOf(project.map.name));
    maps->setCurrentItem(it);
    if (it) maps->scrollToItem(it);
}

QWidget *Editor::calendarControls()
{
    auto panel=new QWidget;
    panel->setObjectName("calendarBar");
    auto box=new QHBoxLayout(panel);
    box->setContentsMargins(0,0,0,0);
    box->setSpacing(4);
    box->addWidget(label("Season"));
    auto seasons=new QButtonGroup(panel);
    const QStringList names{"Spring","Summer","Fall","Winter"};
    for (int i=0;i<names.size();++i) {
        auto pick=button(names[i],"season"+names[i]);
        pick->setCheckable(true);
        pick->setMinimumWidth(42);
        seasons->addButton(pick,i);
        box->addWidget(pick);
    }
    auto allDates=button("All dates","allDates");
    auto day=new QSpinBox;
    day->setObjectName("scheduleDay");
    day->setMaximumWidth(64);
    day->setMinimumWidth(56);
    day->setRange(1,30);
    day->setValue(date.day);
    day->setKeyboardTracking(false);
    auto weekday=new QLabel;
    weekday->setObjectName("weekday");
    auto weather=new QComboBox;
    weather->setObjectName("scheduleWeather");
    choices(weather,{"Sunny","Rain","Snow","Typhoon","Blizzard"});
    auto options=button("Conditions","scheduleOptions");
    auto menu=new QMenu(options);
    options->setMenu(menu);
    auto year=new QSpinBox;
    year->setObjectName("scheduleYear");
    year->setRange(1,200);
    year->setKeyboardTracking(false);
    auto yearAction=new QWidgetAction(menu);
    yearAction->setDefaultWidget(row({label("Year"),year}));
    menu->addAction(yearAction);
    auto spouse=menu->addMenu("");
    bind(spouse,"Spouse","title");
    auto spouses=new QActionGroup(menu);
    spouses->setObjectName("spouses");
    for (const QString name:{"","ann","elli","karen","mary","popuri","goddess"}) {
        auto action=spouse->addAction(name);
        if (name.isEmpty()) bind(action,"Unmarried");
        action->setData(name);
        spouses->addAction(action);
        action->setCheckable(true);
        action->setChecked(name.isEmpty());
    }
    auto children=new QActionGroup(menu);
    for (const QString key:{"No child","Child under 60 days","Child 60+ days"}) {
        auto action=menu->addAction("");
        bind(action,key);
        action->setCheckable(true);
        action->setData(children->actions().size());
        children->addAction(action);
        action->setChecked(action->data().toInt()==0);
    }
    refreshCalendar=[=]{
        const bool on=date.season>=0;
        seasons->button(fieldSeason())->setChecked(true);
        allDates->setText("NPC · "+t("All dates"));
        allDates->setEnabled(on);
        todaySchedules->setEnabled(on);
        for (auto a:children->actions()) a->setEnabled(!date.spouse.isEmpty());
        day->setVisible(on);
        weekday->setVisible(on);
        weather->setVisible(on);
        options->setVisible(on);
        if (!on) return;
        const auto shortDay=QLocale(t.code()).dayName(date.weekday()?date.weekday():7,QLocale::ShortFormat);
        weekday->setText(shortDay+(date.festival()?" ★":""));
        weekday->setToolTip(t("Year %1").arg(date.year)+(date.festival()?" · "+t("Festival schedule"):""));
        options->setText(date.year==1?t("Conditions"):t("Year %1").arg(date.year));
    };
    auto applySeason=[=](int next){
        const int before=date.season;
        date.season=next;
        if (before!=date.season && date.season>=0 && !project.map.name.isEmpty()) {
            const auto target=project.seasonalLayout(project.map.name,date.season==3);
            if (project.names.contains(target) && target!=project.map.name) {
                const auto scroll=scrollPos(view);
                if (!navigate(target)) {
                    date.season=before;
                    refreshCalendar();
                    return;
                }
                panTo(view,scroll);
            }
        }
        if (next<0) resetNpcFilters();
        else todaySchedules->setChecked(true);
        date.day=day->value();
        date.year=year->value();
        date.weather=weather->currentIndex();
        date.spouse=spouses->checkedAction()->data().toString();
        date.child=children->checkedAction()->data().toInt();
        refreshCalendar();
        if (before!=date.season && date.season>=0) {
            QSignalBlocker guard(sceneList);
            bool changed=false;
            for (int i=0;i<scenes.patches.size();++i) {
                const auto &patch=scenes.patches.at(i);
                if (patch.group!="Season" && patch.group!="Parasols") continue;
                auto item=sceneList->topLevelItem(i);
                const auto state=patch.label==QStringList{"Spring","Summer","Fall","Winter"}.at(date.season)?Qt::Checked:Qt::Unchecked;
                if (item->checkState(0)!=state) {
                    item->setCheckState(0,state);
                    changed=true;
                }
            }
            if (changed) rememberScenes();
        }
        prepareSeason();
        previewScenes();
        const bool playing=next>=0 && mainPlayer->playing() && groupFrame>=0;
        routes->setCurrentItem(nullptr);
        updateMaps();
        if (playing) mainPlayer->playNow();
        if (date.season>=0) status->setText(t("Preview only. Other story flags use initial values."));
    };
    connect(seasons,&QButtonGroup::idClicked,this,applySeason);
    connect(allDates,&QPushButton::clicked,this,[applySeason]{applySeason(-1);});
    auto apply=[this,applySeason]{applySeason(date.season);};
    connect(weather,&QComboBox::currentIndexChanged,this,apply);
    for (auto spin:{year,day}) connect(spin,&QSpinBox::valueChanged,this,apply);
    for (auto group:{spouses,children}) connect(group,&QActionGroup::triggered,this,apply);
    auto flag=[=](QString key,bool *value){
        auto action=menu->addAction("");
        bind(action,key);
        action->setCheckable(true);
        connect(action,&QAction::toggled,this,[=](bool on){*value=on; apply();});
    };
    flag("Spouse works",&date.working);
    menu->addSeparator();
    flag("Cliff at winery",&date.winery);
    flag("Met Lou",&date.lou);
    flag("Met Van",&date.van);
    bind(options,"Preview only. Other story flags use initial values.","toolTip");
    box->addSpacing(6);
    box->addWidget(day);
    box->addWidget(weekday);
    box->addWidget(weather);
    box->addWidget(options);
    box->addStretch();
    box->addWidget(allDates);
    translations.append(refreshCalendar);
    refreshCalendar();
    return panel;
}

bool Editor::filterNpcDate() const
{
    return date.season>=0 && todaySchedules->isChecked();
}

void Editor::resetNpcFilters()
{
    allSchedules->setChecked(true);
    auto timeFilter=findChild<QCheckBox*>("filterTime");
    const QSignalBlocker timeGuard(timeFilter),searchGuard(search);
    timeFilter->setChecked(false);
    routes->setProperty("minute",-1);
    if (findChild<QTabWidget*>("catalog")->currentIndex()==2) search->clear();
    routes->setCurrentItem(nullptr);
    groupFrame=-1;
}

void Editor::updateGameNames()
{
    const QStringList keys{"Spring","Summer","Fall","Winter"};
    for (int i=0;i<keys.size();++i)
        if (auto button=findChild<QPushButton*>("season"+keys[i])) button->setText(gameNames.season(i,t));
    if (auto group=findChild<QActionGroup*>("spouses"))
        for (auto action:group->actions())
            if (!action->data().toString().isEmpty()) action->setText(gameNames.actor(action->data().toString()));
}

void Editor::updateMaps()
{
    QString key = pretty(search->text().trimmed());
    const int tab=findChild<QTabWidget*>("catalog")->currentIndex();
    updateFieldItems();
    for (auto tree:{allEvents,routes})
        for (int index=0;index<tree->topLevelItemCount();++index) {
            auto item=tree->topLevelItem(index);
            const int minute=routes->property("minute").toInt();
            const bool excluded=tree==routes && minute>=0 &&
                (minute<item->data(0,Qt::UserRole+1).toInt() || minute>=item->data(0,Qt::UserRole+2).toInt());
            bool filtered=(tree==routes?tab==2:tab==1) &&
                !pretty(item->text(0)).contains(key,Qt::CaseInsensitive);
            if (tree==routes) {
                if (item->data(0,Qt::UserRole+4).toString().contains(key,Qt::CaseInsensitive)) filtered=false;
                if (filterNpcDate()) {
                    const auto name=item->data(0,Qt::UserRole+4).toString();
                    const auto table=scheduleTables.value(name).value(date.choice(name));
                    if (!table.isEmpty() && !item->data(0,Qt::UserRole+10).toStringList().contains(table))
                        filtered=true;
                }
                item->setData(0,Qt::UserRole+9,filtered);
            }
            item->setHidden(excluded || filtered);
        }
    updateNpcs();
    for (int i=0;i<maps->topLevelItemCount();++i) {
        auto it = maps->topLevelItem(i);
        const auto id=it->data(1,Qt::UserRole).toString();
        it->setHidden(tab==0 && !it->text(1).contains(key,Qt::CaseInsensitive)
                      && !pretty(id).contains(key,Qt::CaseInsensitive) && !it->text(0).contains(key));
    }
}

void Editor::displayScript(const QString &symbol, bool remember)
{
    if (!autoScript) bottomTabs->setCurrentIndex(0);
    QString name = symbol.trimmed();
    const auto targets = project.scripts();
    if (!targets.contains(name)) {
        auto matches = targets.filter(name,Qt::CaseInsensitive);
        if (matches.isEmpty() || name.isEmpty()) {
            status->setText(t("No matching script"));
            return;
        }
        name = matches.first();
    }
    if (!leaveSource()) return;
    if (remember && (viewedScripts.isEmpty() || viewedScripts.last()!=name)) viewedScripts.append(name);
    updateBackActions();
    scripts->setCurrentText(name);
    if (!autoScript) revealScript();
    source=mary;
    readSource();
}

void Editor::activateSource(SourceEdit *editor)
{
    source=editor;
    const auto path=source->toolTip();
    external->setEnabled(!path.isEmpty());
    auto label=viewedScripts.isEmpty()?QString():viewedScripts.last();
    const auto file=QFileInfo(path).fileName();
    if (file.startsWith(label)) label=file;
    else if (!file.isEmpty()) label+="   ·   "+file;
    if (editor==regional && !path.isEmpty()) label="text/"+project.textDirectory()+"/script/"+file;
    sourceTitle->setText(label.isEmpty()?t("Scripts and text"):label);
    sourceTitle->setToolTip(path);
    scriptHeader->setToolTip(path);
    auto line=sourcePanel->findChild<QSpinBox*>("line");
    QSignalBlocker guard(line);
    line->setMaximum(source->blockCount());
    line->setValue(source->textCursor().blockNumber()+1);
}

void Editor::readSource()
{
    pendingCursor=-1;
    if (viewedScripts.isEmpty()) return;
    const auto name = viewedScripts.last();
    for (auto editor:{mary,regional}) {
        editor->openFile({},{});
        editor->setToolTip({});
        try {
            const auto path=editor==mary?project.scriptPath(name):project.textPath(name);
            editor->openFile(path,t("No source for this region"));
            editor->setToolTip(path);
        } catch (const std::exception &error) {
            status->setText(QString::fromUtf8(error.what()));
        }
    }
    activateSource(source);
    mary->goToLine(project.scriptLine(name));
    QTextEdit::ExtraSelection focus;
    focus.cursor=mary->textCursor();
    focus.format.setProperty(QTextFormat::FullWidthSelection,true);
    focus.format.setBackground(QColor("#d9f3e5"));
    mary->setExtraSelections({focus});
    source->setFocus();
    updateDirty();
}

QString Editor::eventKey() const
{
    const auto *it=events->currentItem();
    return it?it->data(1,Qt::UserRole+1).toString():missingEvent;
}

void Editor::changeAttributes(const Layout &next,int index)
{
    if (painting || previewing || !project.mapSources.terrainRecords.contains(project.map.terrain)) return;
    auto snapshot=[](const Layout &m){
        Layout data;
        data.attributes=m.attributes;
        data.grid=m.grid;
        data.otherGrids=m.otherGrids;
        return data;
    };
    edits.push(new Stroke([this,prior=snapshot(project.map),after=snapshot(next),index,old=terrain->currentIndex()](bool redo){
        const auto &state=redo?after:prior;
        auto &map=project.map;
        map.attributes=state.attributes;
        map.grid=state.grid;
        map.otherGrids=state.otherGrids;
        updateEvents();
        terrain->setCurrentIndex(redo?index:old);
        refreshAttributeSelection();
        updateDirty();
        updateInfo(canvas->selected());
    }));
}

void Editor::refreshAttributeSelection()
{
    auto layout=static_cast<QGridLayout*>(terrainKeys->layout());
    int index=terrain->currentIndex();
    for (int i=0;i<layout->count();++i) {
        auto panel=layout->itemAt(i)->widget();
        static_cast<AttributeRow*>(panel)->key->setChecked(i==index);
        panel->setAutoFillBackground(i==index);
        if (i==index) {
            auto scroll=findChild<QScrollArea*>("attributeScroll");
            QTimer::singleShot(0,panel,[this,panel,scroll,index]{
                if (!panel->isHidden() && terrain->currentIndex()==index)
                    scroll->ensureWidgetVisible(panel,1,4);
            });
        }
    }
    deleteAttribute->setEnabled(index>0 && !previewing && project.mapSources.terrainRecords.contains(project.map.terrain));
    isolateTerrain->setEnabled(index>=0);
    updateMarks();
}

QWidget *Editor::makeAttributeRow(int i,Terrain attr,bool editable,int count,QStringListModel *model)
{
    auto panel=new AttributeRow;
    auto background=panel->palette();
    background.setColor(QPalette::Window,QColor("#cdece2"));
    panel->setPalette(background);
    panel->setObjectName("attributeRow"+number(i));
    auto grid=new QGridLayout(panel);
    grid->setContentsMargins(1,2,2,3);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(2);
    auto key=panel->key;
    key->setObjectName("attributeIndex"+number(i));
    key->setText(number(i));
    key->setCheckable(true);
    key->setToolTip(terrain->itemText(i)+"\n"+t("%1 cells").arg(count));
    QStringList colors;
    if (attr.blocked) colors<<"#ffa7a7";
    if (attr.water) colors<<"#98d6fa";
    if (!attr.step.isEmpty()) colors<<"#dcc1ff";
    if (!attr.interact.isEmpty()) colors<<"#ffe28b";
    if (colors.isEmpty()) colors<<"#a8ebc2";
    QString fill=colors.first();
    if (colors.size()>1) {
        fill="qlineargradient(x1:0,y1:0,x2:0,y2:1";
        for (int k=0;k<colors.size();++k)
            fill+=QString(",stop:%1 %2,stop:%3 %2").arg(double(k)/colors.size()).arg(colors[k])
                    .arg((k+0.999)/colors.size());
        fill+=")";
    }
    key->setStyleSheet("QToolButton{background:"+fill+";color:#142e28;border:1px solid #849c96;"
                       "font-weight:bold;padding:0}QToolButton:checked{border:3px solid #145d4f}"
                       "QToolButton:hover{border:2px solid #145d4f}");
    int side=qMax(36,fontMetrics().horizontalAdvance("255")+12);
    key->setFixedSize(side,side);
    grid->addWidget(key,0,0,3,1,Qt::AlignTop);
    connect(key,&QToolButton::clicked,this,[this,i,key]{
        terrain->setCurrentIndex(i);
        key->setChecked(true);
        if (!previewing) emit terrain->activated(i);
        if (!showIndices->property("chosen").toBool()) showIndices->setChecked(true);
        isolateTerrain->setChecked(true);
        updateMarks();
    });
    auto toggle=[&](QString name,int col,bool on){
        auto box=new QCheckBox(t(name));
        box->setObjectName("attribute"+name+number(i));
        box->setChecked(on);
        box->setEnabled(editable);
        grid->addWidget(box,0,col);
        return box;
    };
    auto blocked=toggle("Blocked",1,attr.blocked);
    auto water=toggle("Water",2,attr.water);
    auto step=toggle("Step",3,!attr.step.isEmpty());
    auto modify=[this,i,attr,panel](Terrain value){
        if (value==attr || previewing || !panel->parent() || panel->isHidden()) return;
        auto next=project.map;
        next.attributes[i]=value;
        changeAttributes(next,i);
    };
    connect(blocked,&QCheckBox::clicked,panel,[modify,attr](bool on) mutable {
        auto v=attr; v.blocked=on; modify(v);
    });
    connect(water,&QCheckBox::clicked,panel,[modify,attr](bool on) mutable {
        auto v=attr; v.water=on; modify(v);
    });
    auto script=[&](bool stepping,int line){
        auto binding=stepping?attr.step:attr.interact;
        auto title=new QLabel(t(stepping?"Step":"Use"));
        title->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto combo=new TerrainPicker(model);
        combo->setObjectName(QString(stepping?"stepScript":"useScript")+number(i));
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        combo->addItem(shortScript(binding));
        combo->lineEdit()->setPlaceholderText(t("Search scripts"));
        combo->lineEdit()->setCursorPosition(0);
        combo->setToolTip(binding.isEmpty()?t("Empty clears the trigger"):binding);
        combo->completer()->setFilterMode(Qt::MatchContains);
        combo->completer()->setCaseSensitivity(Qt::CaseInsensitive);
        combo->setEnabled(editable);
        auto layout=new QHBoxLayout;
        layout->setSpacing(3);
        layout->addWidget(title);
        layout->addWidget(combo,1);
        grid->addLayout(layout,line,1,1,3);
        auto apply=[=]{
            if (panel->isHidden()) return;
            auto text=combo->currentText().trimmed();
            int n=model->stringList().indexOf(shortScript(text));
            if (n<0) {
                status->setText(t("No matching script"));
                combo->setEditText(shortScript(binding));
                return;
            }
            auto value=attr;
            (stepping?value.step:value.interact)=n?project.scripts().value(n-1):QString();
            modify(value);
            if (stepping && !n) {
                step->setChecked(false);
                title->hide();
                combo->hide();
            }
        };
        connect(combo,&QComboBox::activated,panel,apply);
        connect(combo->lineEdit(),&QLineEdit::returnPressed,panel,apply);
        if (stepping) {
            title->setVisible(step->isChecked());
            combo->setVisible(step->isChecked());
            connect(step,&QCheckBox::clicked,panel,[=](bool on){
                title->setVisible(on);
                combo->setVisible(on);
                if (on) {combo->setFocus(); combo->showPopup();}
                else {auto value=attr; value.step.clear(); modify(value);}
            });
            connect(combo->lineEdit(),&QLineEdit::editingFinished,panel,[=]{
                if (binding.isEmpty() && !combo->view()->isVisible() && combo->currentText().isEmpty()) {
                    step->setChecked(false); title->hide(); combo->hide();
                }
            });
        }
    };
    script(true,1);
    script(false,2);
    return panel;
}

void Editor::updateEvents()
{
    const auto &m = displayed();
    const auto previous=eventKey();
    const auto offset=events->verticalScrollBar()->value();
    const int oldCell=events->currentItem()?events->currentItem()->data(0,Qt::UserRole).toInt():-1;
    QTreeWidgetItem *restore=nullptr;
    QSignalBlocker guard(terrain);
    const int old = terrain->currentIndex();
    setEvent->setEnabled(!m.grid.isEmpty() && !previewing);
    for (auto key:{"unbindRow","unbindEvent"}) findChild<QPushButton*>(key)->setEnabled(setEvent->isEnabled());
    auto keys=static_cast<QGridLayout*>(terrainKeys->layout());
    auto model=terrainKeys->findChild<QStringListModel*>("attributeScripts");
    if (!model) {
        model=new QStringListModel(terrainKeys);
        model->setObjectName("attributeScripts");
    }
    QStringList names{QString()};
    for (const auto &symbol:project.scripts()) names.append(shortScript(symbol));
    if (names!=model->stringList()) model->setStringList(names);
    if (terrainScript->model()!=model) {
        terrainScript->setModel(model);
        terrainScript->completer()->setFilterMode(Qt::MatchContains);
        terrainScript->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    }
    terrainScript->setEnabled(!m.grid.isEmpty() && !previewing);
    terrainAction->setEnabled(!m.grid.isEmpty() && !previewing);
    const bool editable=!previewing && project.mapSources.terrainRecords.contains(m.terrain);
    const QString labels=t("Water")+t("Blocked")+t("Step")+t("Use")+t("Search scripts");
    auto removeRow=[&](int i){
        auto item=keys->takeAt(i);
        item->widget()->hide();
        item->widget()->deleteLater();
        delete item;
    };
    while (keys->count()>m.attributes.size()) removeRow(keys->count()-1);
    addAttribute->setEnabled(editable && !m.attributes.isEmpty() && m.attributes.size()<256);
    terrain->clear();
    terrain->setEnabled(!m.grid.isEmpty() && !previewing);
    events->clear();
    QVector<int> first(m.attributes.size(),-1),counts(m.attributes.size());
    for (int i=0;i<m.grid.size(); ++i) {
        const int n=m.grid.at(i);
        if (!counts[n]++) first[n]=i;
    }
    for (int i=0; i<m.attributes.size(); ++i) {
        const auto &attr = m.attributes.at(i);
        QString desc = attr.blocked ? t("Blocked") : t("Walkable");
        if (attr.water) desc+=" · "+t("Water");
        if (!attr.step.isEmpty()) desc+=" · "+t("Step")+" "+shortScript(attr.step).section('_',0,0);
        if (!attr.interact.isEmpty()) desc+=" · "+t("Use")+" "+shortScript(attr.interact).section('_',0,0);
        terrain->addItem(number(i)+"  "+desc);
        const QVariantList state{labels,editable,attr.blocked,attr.water,attr.step,attr.interact,counts[i]};
        auto oldPanel=i<keys->count()?keys->itemAt(i)->widget():nullptr;
        if (!oldPanel || oldPanel->property("state").toList()!=state) {
            auto panel=makeAttributeRow(i,attr,editable,counts[i],model);
            panel->setProperty("state",state);
            if (oldPanel) {
                delete keys->replaceWidget(oldPanel,panel);
                oldPanel->hide();
                oldPanel->deleteLater();
            } else keys->addWidget(panel,i,0);
            panel->show();
        }
        auto addEvent = [&](const QString &symbol, const QString &kind) {
            if (symbol.isEmpty() || first[i]<0) return;
            auto item = new QTreeWidgetItem(events,{number(i)+" "+t(kind),shortScript(symbol)});
            const auto key=kind+"/"+symbol;
            item->setData(1,Qt::UserRole+1,key);
            if (key==previous && (!restore || first[i]==oldCell)) restore=item;
            item->setData(0,Qt::UserRole,first[i]);
            item->setData(1,Qt::UserRole,symbol);
            item->setToolTip(1,symbol+"\n"+t("%1 cells").arg(counts[i]));
            item->setForeground(0,QColor("#166957"));
        };
        addEvent(attr.step,"Step");
        addEvent(attr.interact,"Use");
    }
    syncFieldEvents();
    if (previous.startsWith("field/")) for (int i=0;i<events->topLevelItemCount();++i) {
        auto row=events->topLevelItem(i);
        if (row->data(1,Qt::UserRole+1).toString()==previous) restore=row;
    }
    if (restore) {
        events->setCurrentItem(restore);
        events->verticalScrollBar()->setValue(offset);
        events->scrollToItem(restore,QAbstractItemView::EnsureVisible);
    }
    missingEvent=restore?QString():previous;
    if (old>=0 && old<terrain->count()) terrain->setCurrentIndex(old);
    refreshAttributeSelection();
    eventInfo->setText(m.grid.isEmpty()?t("No terrain grid"):t("Double-click a trigger to read its script."));
    if (canvas->inBounds(canvas->selected())) inspect(canvas->selected());
}

void Editor::inspect(QPoint pos,bool reveal)
{
    if (!canvas->inBounds(pos)) return;
    canvas->select(pos);
    updateInfo(pos);
    if (reveal && !displayed().grid.isEmpty()) {
        terrain->setCurrentIndex(displayed().grid.at(pos.y()*displayed().width+pos.x()));
        refreshAttributeSelection();
    }
    for (const auto &marker:canvas->fieldMarkers()) if (marker.tiles().contains(pos*8)) {
        eventInfo->setText(t("Field items")+" · "+t("Blocked")+" · "+marker.action);
        if (marker.script.isEmpty() && eventKey().startsWith("field/")) events->setCurrentItem(nullptr);
        if (!marker.script.isEmpty()) {
            const auto key="field/"+marker.script+"/"+number(marker.row);
            for (int i=0;i<events->topLevelItemCount();++i) {
                auto row=events->topLevelItem(i);
                if (row->data(1,Qt::UserRole+1).toString()==key) {
                    events->setCurrentItem(row);
                    events->scrollToItem(row);
                    scripts->setCurrentText(marker.script);
                    break;
                }
            }
        }
        return;
    }
    const auto &m=displayed();
    if (m.grid.isEmpty()) return;
    const int index=m.grid.at(pos.y()*m.width+pos.x());
    const auto &a=m.attributes.at(index);
    QString info = number(pos.x())+", "+number(pos.y())+"  ·  "+terrain->itemText(index);
    eventInfo->setText(info);
    if (reveal && (!a.step.isEmpty() || !a.interact.isEmpty())) {

        const QString sym = a.interact.isEmpty()?a.step:a.interact;
        scripts->setCurrentText(sym);
        for (int i=0;i<events->topLevelItemCount();++i) {
            auto it=events->topLevelItem(i);
            if (it->data(1,Qt::UserRole).toString()==sym) {events->setCurrentItem(it); break;}
        }
    }
}

void Editor::updateInfo(QPoint pos)
{
    const auto &m = displayed();
    if (!canvas->inBounds(pos)) pos=canvas->selected();
    if (!canvas->inBounds(pos)) {
        selected->setText(t("Select a cell"));
        status->setText(t("Right click picks a tile. Middle drag pans. Ctrl + wheel zooms."));
        return;
    }
    const int i=pos.y()*m.width+pos.x();
    const QString coords=number(pos.x())+", "+number(pos.y());
    QStringList info;
    for (int z=0;z<3;++z) info<<"BG"+number(3-z)+" "+hex(m.cells[z].at(i));
    if (!m.grid.isEmpty()) info<<t("Terrain")+" "+number(m.grid.at(i));
    status->setText(coords+"    "+info.join("    "));
    selected->setText(coords+"   ·   "+(active()==-1 ? t("Terrain")+" "+number(m.grid.value(i)) :
        t("Tile")+" "+number(m.cells[active()].at(i)&NoTile)+"   "+hex(m.cells[active()].at(i))));
}

void Editor::updateLayer()
{
    const bool isTerrain=active()==-1;
    for (auto w:QList<QWidget*>{tileMode->parentWidget(),brushInfo,sheet,assetInfo}) w->setVisible(!isTerrain);
    if (!tilesDock->isFloating()) {
        if (isTerrain) tilesDock->setMaximumHeight(tilesDock->minimumSizeHint().height()+8);
        else tilesDock->setMaximumHeight(QWIDGETSIZE_MAX);
    }
    if (stampLayer!=active()) stamp.clear();
    updateBrush();
    if (isTerrain && !overlay->checkedId() && !editorSettings().contains("ui/overlay")) overlay->button(4)->setChecked(true);
    restoreTool();
    updateInfo(canvas->selected());
}

void Editor::updateBrush()
{
    if (project.map.name.isEmpty()) return;
    const int b = bank->currentData().toInt();
    const bool raw=tileMode->currentIndex()==1;
    for (auto control:QList<QWidget*>{bank,flipX,flipY}) control->setVisible(raw);
    const bool packed=active()>=0 && (tileMode->currentIndex()==0 || tileMode->currentIndex()==2);
    componentCells.clear();
    atlas->setGrouping(packed?(tileMode->currentIndex()==0?4:2):0);
    atlas->setImage(packed?componentSheet(tileMode->currentIndex()==0?4:2):raw?project.atlas(palette->currentIndex(),b):
        (previewing?preview:project).render(palette->currentIndex(),active()<0?7:1<<active()));
    if (stamp.isEmpty()) stampSize={1,1};
    canvas->setStamp(stampSize);
    atlas->setStamp(stampSize);
    if (stamp.isEmpty()) atlas->select(raw?QPoint(brush%16,brush/16):QPoint(-1,-1));
    brushInfo->setText(t("Tile")+" "+number(brush)+"    "+hex(brush|(b<<12)|(flipX->isChecked()<<10)|(flipY->isChecked()<<11)));
    const auto &m = project.map;
    if (stamp.isEmpty() && !raw) brushInfo->setText(t("Pick a component first"));
    if (!stamp.isEmpty()) brushInfo->setText(number(stampSize.width())+" × "+number(stampSize.height())+"  ·  "+t("Components"));
    const auto refs=project.users(m.tiles);
    const QString files=project.mapSources.layoutPaths.value(m.name)+"\n"+m.tiles+"\n"+m.palettes.value(palette->currentIndex());
    assetInfo->setText(t("Used by %1 layouts").arg(refs.size())+"  ·  "+QFileInfo(m.tiles).fileName());
    assetInfo->setToolTip(files+"\n"+refs.join("\n"));
}

void Editor::updateMarks()
{
    const auto &m = displayed();
    const int mode=overlay->checkedId();
    canvas->fishingLabels.clear();
    if (isolateTerrain && isolateTerrain->isChecked() && terrain->currentIndex()>=0 && !m.grid.isEmpty()) {
        const int index=terrain->currentIndex();
        QImage image(m.width,m.height,QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        QByteArray flags(m.grid.size(),0);
        for (int i=0;i<m.grid.size();++i) if (m.grid.at(i)==index) {
            image.setPixel(i%m.width,i/m.width,qRgba(5,65,83,182));
            flags[i]=1;
        }
        if (!showIndices->isChecked()) flags.clear();
        canvas->setMarks(image,flags,index,showIndices->isChecked()?m.grid:QVector<int>());
        return;
    }
    if (mode==5) {
        QImage image(m.width,m.height,QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        const auto location=project.locationForLayout(m.name);
        for (auto it=project.fishing.cend();it!=project.fishing.cbegin();) {
            --it;
            if (it->map!=location) continue;
            painter.fillRect(it->bounds,QColor::fromHsv((it.key()%360*137+180)%360,190,215,130));
            canvas->fishingLabels.append({it->bounds,QString::number(it.key())+" · "+it->area.mid(13)});
        }
        painter.end();
        canvas->setMarks(image);
        return;
    }
    const bool numbered=showIndices && showIndices->isChecked();
    if (m.grid.isEmpty() || (mode==0 && !numbered)) {canvas->setMarks({});return;}
    QImage mask(m.width,m.height,QImage::Format_ARGB32);
    mask.fill(Qt::transparent);
    QByteArray flags(m.grid.size(),0);
    for (int i=0; i<m.grid.size(); ++i) {
        const auto &a=m.attributes.at(m.grid.at(i));
        QRgb color=0;
        if (numbered && (mode==0 || mode==4)) flags[i]=1;
        if ((mode==1 || mode==4) && a.blocked) { color=qRgba(211,40,57,126); flags.data()[i]|=1; }
        if ((mode==3 || mode==4) && a.water) { color=qRgba(27,105,223,148); flags.data()[i]|=2; }
        if (mode==2 || mode==4) {
            if (!a.interact.isEmpty()) { color=qRgba(233,158,9,164); flags.data()[i]|=8; }
            if (!a.step.isEmpty()) { color=qRgba(131,55,212,163); flags.data()[i]|=4; }
        }
        mask.setPixel(i%m.width,i/m.width,color);
    }
    // Runtime objects replace BG2 cells. Do not draw the original terrain
    // letters or tint over their images when the map overlay is enabled.
    if (visible[1]->isChecked()) for (const auto &marker:canvas->fieldMarkers()) {
        if (marker.sprite.isNull()) continue;
        const QRect area=marker.tiles();
        for (int y=area.top()/8;y<=area.bottom()/8 && y<m.height;++y)
            for (int x=area.left()/8;x<=area.right()/8 && x<m.width;++x) {
                flags[y*m.width+x]=0;
                mask.setPixel(x,y,0);
            }
    }
    canvas->setMarks(mask,flags,-1,numbered?m.grid:QVector<int>());
}

void Editor::centerAt(QPoint p)
{
    const int s=canvas->pitch();
    view->ensureVisible(p.x()*s+s/2,p.y()*s+s/2,view->viewport()->width()/2,view->viewport()->height()/2);
}

void Editor::zoom(int scale,QPoint anchor)
{
    if (project.map.name.isEmpty()) return;
    const auto extent=view->viewport()->size();
    if (scale==0) scale=qMin(extent.width()/(project.map.width*8),extent.height()/(project.map.height*8));
    if (anchor.x()<0) anchor=canvas->mapFrom(view->viewport(),view->viewport()->rect().center());
    const auto fixed = canvas->mapTo(view->viewport(),anchor);
    const int previous=canvas->scale();
    canvas->setScale(scale);
    editorSettings().setValue("ui/mapScale",canvas->scale());
    panTo(view,anchor*(double(canvas->scale())/previous)-fixed);
    zoomText->setText(number(canvas->scale()*100)+"%");
}

void Editor::render()
{
    if (project.map.name.isEmpty()) return;
    int mask=0;
    for (int i=0;i<3;++i) if (visible[i]->isChecked()) mask|=1<<i;
    auto display=previewing?preview:seasonView;
    display.map=displayed();
    // Field items replace BG2 cells before BG1 is drawn. Keep these runtime
    // writes out of the selected layout, tile brush and undo history.
    auto &cells=display.map.cells[1];
    QList<QPair<QPoint,QImage>> sprites;
    if (mask&2) for (const auto &marker:canvas->fieldMarkers()) {
        if (marker.sprite.isNull()) continue;
        const auto rect=marker.tiles();
        for (int y=rect.top()/8;y<=rect.bottom()/8 && y<display.map.height;++y)
            for (int x=rect.left()/8;x<=rect.right()/8 && x<display.map.width;++x)
                cells[y*display.map.width+x]=0x3ff;
        sprites.append({rect.topLeft(),marker.sprite});
    }
    canvas->setImage(display.render(palette->currentIndex(),mask,sprites));
    updateMarks();
}

void Editor::queueRender()
{
    if (renderQueued) return;
    renderQueued=true;
    QTimer::singleShot(0,this,[this]{
        renderQueued=false;
        render();
    });
}

int Editor::active() const { return layer->checkedId()==3?-1:layer->checkedId(); }

int Editor::value(int channel,int index) const
{
    return channel<0?project.map.grid.at(index):project.map.cells[channel].at(index);
}

void Editor::assign(int channel,int index,int data)
{
    if (channel<0) project.map.grid[index]=data;
    else project.map.cells[channel][index]=quint16(data);
}

void Editor::apply(QPoint p,Canvas::Tool mode)
{
    const auto &m=project.map;
    if (!canvas->inBounds(p)) return;
    const int z=strokeLayer;
    const int index=p.y()*m.width+p.x();
    if (mode==Canvas::Inspect) {inspect(p,true);return;}
    if (previewing) return;
    if (z<0 ? m.grid.isEmpty() : m.layers.value(z).isEmpty()) return;
    const int old=value(z,index);
    if (z>=0 && !visible[z]->isChecked()) {
        status->setText(t("Show the active layer before painting."));
        return;
    }
    if ((mode==Canvas::Paint || mode==Canvas::Fill) && stamp.isEmpty() && z>=0 && tileMode->currentIndex()!=1) {
        status->setText(t("Pick a component first"));
        return;
    }
    if (mode==Canvas::Paint && !stamp.isEmpty() && z==stampLayer) {
        for (int row=0;row<stampSize.height() && p.y()+row<m.height;++row)
            for (int col=0;col<stampSize.width() && p.x()+col<m.width;++col) {
                const int dst=index+row*m.width+col;
                const int data=stamp.at(row*stampSize.width()+col);
                if (value(z,dst)==data) continue;
                if (!before.contains(dst)) before.insert(dst,value(z,dst));
                assign(z,dst,data);
            }
        canvas->select(p);
        queueRender();
        return;
    }
    if (mode==Canvas::Fill && stamp.size()>1) {
        status->setText(t("Select one tile to fill"));
        return;
    }
    int next=z<0 ? terrain->currentIndex() : mode==Canvas::Erase ? NoTile :
        stamp.size()==1?stamp.first():
        brush|(bank->currentData().toInt()<<12)|(flipX->isChecked()<<10)|(flipY->isChecked()<<11);
    if (z<0 && terrainAction->currentIndex()>0) {
        Terrain entry=m.attributes[old];
        const int op=terrainAction->currentIndex();
        const bool enable=op%2;
        if (op<=2) entry.blocked=enable;
        else if (op<=4) entry.water=enable;
        else {
            auto &target=op<=6?entry.step:entry.interact;
            target.clear();
            if (enable) {
                auto text=shortScript(terrainScript->currentText().trimmed());
                int match=terrainScript->findText(text);
                if (match<=0) {status->setText(t("No matching script"));return;}
                target=project.scripts().value(match-1);
            }
        }
        if (entry==m.attributes.at(old)) return;
        next=project.eventIndex(entry);
        if (next<0) {status->setText(t("Cannot extend terrain table"));return;}
    }
    if (next<0 || old==next) return;
    auto write=[&](int i){
        if (!before.contains(i)) before.insert(i,value(z,i));
        assign(z,i,next);
    };
    write(index);
    if (mode==Canvas::Fill) {
        QList<int> stack{index};
        auto visit=[&](int i){if (value(z,i)==old) {write(i);stack.append(i);}};
        while (!stack.isEmpty()) {
            const int i=stack.takeLast();
            if (i%m.width) visit(i-1);
            if (i%m.width<m.width-1) visit(i+1);
            if (i>=m.width) visit(i-m.width);
            if (i<m.width*(m.height-1)) visit(i+m.width);
        }
    }
    canvas->select(p);
    queueRender();
}

void Editor::finish()
{
    painting=false;
    if (before.isEmpty()) return;
    const int z=strokeLayer;
    QHash<int,int> after;
    for (auto it=before.cbegin();it!=before.cend();++it) after.insert(it.key(),value(z,it.key()));
    const auto extra=z<0 && originalCount>=0?project.map.attributes.mid(originalCount):QVector<Terrain>();
    edits.push(new Stroke([this,z,after,prior=before,extra,oldCount=originalCount](bool redo){
        if (!extra.isEmpty()) {
            project.map.attributes.resize(oldCount);
            if (redo) project.map.attributes+=extra;
        }
        const auto &data=redo?after:prior;
        for (auto it=data.cbegin();it!=data.cend();++it) assign(z,it.key(),it.value());
        if (z<0) {
            updateEvents();
            if (terrainAction->currentIndex()>0 && canvas->inBounds(canvas->selected())) {
                auto p=canvas->selected();
                terrain->setCurrentIndex(project.map.grid.value(p.y()*project.map.width+p.x()));
            }
        }
        updateDirty();
        updateInfo(canvas->selected());
        queueRender();
    }));
    before.clear();
}

bool Editor::dirty(int channel) const
{
    if (channel>=0) return baseline.cells[channel]!=project.map.cells[channel];
    return baseline.grid!=project.map.grid || baseline.otherGrids!=project.map.otherGrids ||
           (project.mapSources.terrainRecords.contains(project.map.terrain) &&
            baseline.attributes!=project.map.attributes);
}

void Editor::changeField(QString slot,QString kind,int season,QPoint pos)
{
    auto next=fields;
    const auto error=next.change(slot,npcMap,kind,season,pos,QSize(project.map.width,project.map.height)*8);
    if (!error.isEmpty()) { status->setText(t(error)); return; }
    applyFields(next);
}

void Editor::applyFields(const FieldTable &next)
{
    edits.push(new FieldStroke([this,prior=fields,next](bool redo){
        fields=redo?next:prior;
        rebuildFields();
        updateFieldItems();
        updateDirty();
    }));
    canvas->setFocus();
    editActions();
}

void Editor::updateDirty()
{
    int count=int(mary->modified())+int(regional->modified());
    count+=fields.changes(originalFields);
    for (int i=-1;i<3;++i) count+=dirty(i);
    saveButton->setEnabled(count>0);
    changed->setText(count?t("%1 modified files").arg(count):QString());
    setWindowTitle((count?"* ":"")+project.map.name+"  ·  fomtmap");
}

bool Editor::save(bool keepScript)
{
    if (painting) return false;
    const auto &m=project.map;
    for (int z=0;z<3;++z) {
        if (!dirty(z)) continue;
        const auto users=project.users(m.layers.value(z));
        if (users.size()<2) continue;
        const auto msg = m.layers.at(z)+"\n\n"+t("Affected layouts")+"\n"+users.join(", ");
        if (QMessageBox::question(this,t("Save"),msg,QMessageBox::Save|QMessageBox::Cancel,
                                  QMessageBox::Cancel)!=QMessageBox::Save) return false;
    }
    if (dirty(-1)) {
        const auto users=project.users(m.terrain);
        const auto msg = t("Edit terrain in %1?").arg(m.terrain)+"\n\n"+
            t("Affected layouts")+"\n"+users.join(", ")+"\n\n"+t("Shared source branches may affect multiple regions.");
        if (QMessageBox::question(this,t("Terrain"),msg,QMessageBox::Save|QMessageBox::Cancel,
                                  QMessageBox::Cancel)!=QMessageBox::Save) return false;
    }
    try {
        if (!keepScript) {
            mary->save();
            regional->save();
        }
        fields.save(project.root,originalFields);
        originalFields=fields;
        updateDirty();
        for (int channel=-1;channel<3;++channel) {
            if (!dirty(channel)) continue;
            project.save(channel);
            if (channel==-1) {
                baseline.grid=m.grid;
                baseline.attributes=m.attributes;
                baseline.otherGrids=m.otherGrids;
            }
            else baseline.cells[channel]=m.cells[channel];
            updateDirty();
        }
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
        return false;
    }
    status->setText(t("Saved and verified"));
    return true;
}

bool Editor::canLeave(bool keepScript)
{
    if (!closeRoute()) return false;
    if (painting) return false;
    if (!saveButton->isEnabled()) return true;
    if (keepScript && !fields.changes(originalFields) &&
        !dirty(-1) && !dirty(0) && !dirty(1) && !dirty(2)) return true;
    const auto answer=QMessageBox::question(this,t("Unsaved changes"),t("Save changes to %1?").arg(project.map.name),
        QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
    return answer==QMessageBox::Discard || (answer==QMessageBox::Save && save(keepScript));
}

void Editor::showError(const QString &message)
{
    QMessageBox::critical(this,t("Project error"),message);
}

void Editor::closeEvent(QCloseEvent *event)
{
    if (canLeave()) {
        auto settings=editorSettings();
        if (layoutLoaded) {
            setScriptExpanded(false);
            suspendFloats(false);
            settings.setValue("ui/docks",focusLayout.isEmpty()?workspace->saveState(1):focusLayout);
            suspendFloats(true);
        }
        settings.setValue("ui/geometry",saveGeometry());
        settings.setValue("ui/scriptZoom",mary->zoomLevel());
        settings.setValue("ui/textZoom",regional->zoomLevel());
        event->accept();
    }
    else event->ignore();
}

void Editor::listScenes()
{
    QSignalBlocker guard(sceneList);
    const int rows=qBound(1,int(scenes.patches.size()),7);
    sceneList->setVisible(!scenes.patches.isEmpty());
    sceneList->setMaximumHeight((rows+1)*(fontMetrics().height()+10)+5);
    baseButton->setVisible(!scenes.patches.isEmpty());
    for (int i=0;i<scenes.patches.size();++i) {
        const auto &p=scenes.patches.at(i);
        auto it=sceneList->topLevelItem(i);
        if (!it) {
            it=new QTreeWidgetItem(sceneList);
            it->setCheckState(0,Qt::Unchecked);
        }
        it->setText(0,t(p.group));
        const auto season=QStringList{"Spring","Summer","Fall","Winter"}.indexOf(p.label);
        it->setText(1,season<0?t(p.label):gameNames.season(season,t));
        it->setToolTip(0,p.condition);
        it->setToolTip(1,p.declaration);
    }
    baseButton->setEnabled(previewing);
    describeScene();
    if (!project.map.name.isEmpty())
        mapTitle->setText(gameNames.layout(project.map.name,t)+(previewing?"  ·  "+t("Preview"):""));
}

void Editor::describeScene()
{
    const int index=sceneList->indexOfTopLevelItem(sceneList->currentItem());
    if (index<0 || index>=scenes.patches.size()) {
        const QString text=scenes.patches.isEmpty()?t("No supported scene for this layout."):
            t("Select progress to preview. Edits are disabled during preview.");
        sceneInfo->setText(text);
    } else {
        const auto &p=scenes.patches.at(index);
        sceneInfo->setText(QString("(%1, %2)   %3 × %4\n%5\n%6\n%7")
            .arg(p.area.x()).arg(p.area.y()).arg(p.area.width()).arg(p.area.height())
            .arg(QString(p.condition).replace('_',"_\u200b"),p.source,p.declaration));
    }
    sceneInfo->setToolTip(scenes.unavailable.join("\n"));
}

void Editor::rememberScenes()
{
    auto &saved=choicesByMap[project.map.name];
    saved.clear();
    for (int i=0;i<scenes.patches.size();++i)
        if (sceneList->topLevelItem(i)->checkState(0)==Qt::Checked) saved.append(scenes.patches[i].key());
    if (!project.root.isEmpty() && !scenes.patches.isEmpty())
        editorSettings().setValue("selected/"+localKey(),saved);
}

void Editor::restoreTool()
{
    for (auto op : {Canvas::Paint,Canvas::Pick,Canvas::Erase,Canvas::Fill})
        tools->button(op)->setEnabled(!previewing && !(op==Canvas::Erase && active()==-1));
    const bool fallback=layer->checkedId()!=preferredLayer && preferredTool!=Canvas::Pan;
    const int actual=!fallback && tools->button(preferredTool)->isEnabled()?preferredTool:Canvas::Inspect;
    tools->button(actual)->setChecked(true);
    canvas->setTool(Canvas::Tool(actual));
}

void Editor::previewScenes()
{
    QList<int> selectedPatches;
    for (int i=0;i<scenes.patches.size();++i)
        if (sceneList->topLevelItem(i)->checkState(0)==Qt::Checked) selectedPatches.append(i);
    previewing=!selectedPatches.isEmpty();
    if (previewing) {
        preview=seasonView;
        preview.map=project.map;
        scenes.apply(preview,selectedPatches);
    } else preview={};
    baseButton->setEnabled(previewing);
    restoreTool();
    editActions();
    atlas->setEnabled(!previewing);
    updateBrush();
    mapTitle->setText(gameNames.layout(project.map.name,t)+(previewing?"  ·  "+t("Preview"):""));
    updateEvents();
    updateInfo(canvas->selected());
    render();
}
