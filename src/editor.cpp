#include "editor.h"

#include <QtWidgets>
#include <algorithm>

namespace {
QString number(int n) { return QString::number(n); }
QString hex(int n) { return QString("0x%1").arg(n, 4, 16, QChar('0')); }
QString pretty(QString name) { return name.replace('_', ' '); }
QString shortScript(const QString &symbol) { return QString(symbol).remove("EventScript_"); }
constexpr int NoTile = 0x3ff;

class Stroke final : public QUndoCommand
{
public:
    Stroke(std::function<void(bool)> fn) : change(std::move(fn)) {}
    void undo() override { change(false); }
    void redo() override { change(true); }
private:
    std::function<void(bool)> change;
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

Editor::Editor(const QString &language, QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle("fomtmap");
    setMinimumSize(975, 640);
    const QSize area = screen()->availableGeometry().size();
    resize(qMin(1480, area.width() - 44), qMin(944, area.height() - 72));
    setStyleSheet(R"(
        QMainWindow, QStatusBar {background:#f6f7f3}
        QWidget {color:#203d3a}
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
            padding:5px 8px; min-height:18px
        }
        QPushButton:hover {background:#e4f1e9; border-color:#80b4a6}
        QPushButton:checked {background:#166957; border-color:#166957; color:white}
        QPushButton:disabled, QCheckBox:disabled {color:#9badab}
        QComboBox {padding-right:18px}
        QLineEdit:focus, QComboBox:focus {border-color:#49a68d}
        QComboBox QLineEdit {border:none; padding:0}
        QTreeWidget, QPlainTextEdit, QScrollArea {background:#fff; border:1px solid #dee6e0; border-radius:4px}
        QTreeWidget::item {padding:4px 3px}
        QTreeWidget::item:hover {background:#edf4ed}
        QTreeWidget::item:selected {background:#d5ede2; color:#105d49}
        QHeaderView::section {border:0; background:#edf2ee; padding:5px; color:#536e69}
        QTabWidget::pane {border:0}
        QTabBar::tab {padding:8px 12px; color:#67817c; border-bottom:2px solid #dfe7e3}
        QTabBar::tab:selected {color:#116d58; border-bottom:2px solid #116d58}
        QStatusBar::item {border:0}
        QToolTip {background:#173c39; color:white; padding:5px; border:0}
    )");
    auto main = new QWidget;
    auto root = new QVBoxLayout(main);
    root->setContentsMargins(0,0,0,0);
    root->setSpacing(0);
    root->addWidget(toolbar());
    auto splitter = new QSplitter;
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(3);
    splitter->addWidget(browser());
    splitter->addWidget(middle());
    splitter->addWidget(inspector());
    splitter->setStretchFactor(1,1);
    splitter->setSizes({222, 760, 335});
    root->addWidget(workspace = splitter, 1);
    setCentralWidget(main);
    statusBar()->addWidget(status = label(""),1);
    statusBar()->addPermanentWidget(changed = label(""));
    changed->setObjectName("changed");
    workspace->setEnabled(false);
    for (auto b : {backButton, saveButton, undoButton, redoButton}) b->setEnabled(false);
    connect(&edits, &QUndoStack::canUndoChanged,this,&Editor::editActions);
    connect(&edits, &QUndoStack::canRedoChanged,this,&Editor::editActions);
    connect(source,&QPlainTextEdit::undoAvailable,this,&Editor::editActions);
    connect(source,&QPlainTextEdit::redoAvailable,this,&Editor::editActions);
    connect(qApp,&QApplication::focusChanged,this,&Editor::editActions);
    connect(source->document(),&QTextDocument::modificationChanged,this,&Editor::updateDirty);
    QString lang = language.isEmpty() ? QSettings().value("language", "zh_CN").toString() : language;
    languageBox->setCurrentIndex(qMax(0,languageBox->findData(lang)));
    translate();
    connect(languageBox,&QComboBox::currentIndexChanged,this,[this]{
        translate();
        QSettings().setValue("language", t.code());
    });
}

QWidget *Editor::toolbar()
{
    auto top = new QWidget;
    top->setObjectName("top");
    auto line = new QHBoxLayout(top);
    line->setContentsMargins(14,9,14,9);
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
    connect(saveButton,&QPushButton::clicked,this,&Editor::save);
    connect(undoButton,&QPushButton::clicked,this,[this]{
        if (source->hasFocus()) source->undo(); else if (!previewing) edits.undo();
    });
    connect(redoButton,&QPushButton::clicked,this,[this]{
        if (source->hasFocus()) source->redo(); else if (!previewing) edits.redo();
    });
    line->addStretch();
    regionBox = new QComboBox;
    regionBox->setObjectName("region");
    regionBox->addItems({"JP","US","EU","DE"});
    line->addWidget(label("Game region"));
    line->addWidget(regionBox);
    line->addSpacing(8);
    languageBox = new QComboBox;
    languageBox->setObjectName("language");
    languageBox->addItem("简体中文","zh_CN");
    languageBox->addItem("English","en");
    languageBox->addItem("日本語","ja");
    languageBox->addItem("Deutsch","de");
    line->addWidget(label("Interface"));
    line->addWidget(languageBox);
    connect(regionBox,&QComboBox::currentTextChanged,this,[this](const QString &value){
        if (project.root.isEmpty()) return;
        const auto target=value.toLower();
        QSignalBlocker guard(regionBox);
        // A pending save belongs to the old region, including its visible label.
        regionBox->setCurrentText(project.region.toUpper());
        switchRegion(target);
    });
    return top;
}

QWidget *Editor::browser()
{
    auto left = new QWidget;
    left->setObjectName("left");
    left->setMinimumWidth(165);
    auto panel = new QVBoxLayout(left);
    auto head = label("Layouts");
    head->setObjectName("caption");
    panel->addWidget(head);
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
    panel->addWidget(maps,1);
    // Keep scene selection available while browsing tiles, scripts and events.
    auto sceneFrame = new QWidget;
    sceneFrame->setObjectName("sceneFrame");
    auto sceneBox = new QVBoxLayout(sceneFrame);
    sceneBox->setContentsMargins(0,3,0,0);
    auto sceneCaption=label("Scenes");
    sceneCaption->setObjectName("caption");
    baseButton=button("Return to base","base");
    sceneBox->addWidget(row({sceneCaption,nullptr,baseButton}));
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
    box->setContentsMargins(10,8,10,6);
    mapTitle = label("");
    mapTitle->setObjectName("title");
    mapTitle->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    sizeInfo = label("");
    auto minus = button(""); minus->setText("−");
    auto plus = button(""); plus->setText("+");
    zoomText = button("");
    zoomText->setText("200%");
    minus->setFixedWidth(32);
    plus->setFixedWidth(32);
    zoomText->setFixedWidth(64);
    bind(zoomText,"Fit to view","toolTip");
    box->addWidget(row({mapTitle,sizeInfo,minus,zoomText,plus}));
    tools = new QButtonGroup(this);
    auto toolRow = new QHBoxLayout;
    toolRow->setSpacing(3);
    const QStringList names{"Inspect","Paint","Pick","Erase","Fill","Pan"};
    for (int i=0; i<names.size(); ++i) {
        auto b = button(names[i],names[i].toLower());
        b->setCheckable(true);
        tools->addButton(b,i);
        toolRow->addWidget(b);
    }
    tools->button(Canvas::Inspect)->setChecked(true);
    toolRow->addStretch();
    auto grid = new QCheckBox;
    bind(grid,"Grid");
    toolRow->addWidget(grid);
    box->addLayout(toolRow);
    auto modes=new QHBoxLayout;
    modes->setSpacing(3);
    overlay=new QButtonGroup(this);
    overlay->setObjectName("overlay");
    const QStringList overlays{"No overlay","Collision","Events","Water","All"};
    for (int i=0;i<overlays.size();++i) {
        auto mode=button(overlays[i],"overlay"+number(i));
        mode->setCheckable(true);
        overlay->addButton(mode,i);
        modes->addWidget(mode);
    }
    modes->addStretch();
    overlay->button(0)->setChecked(true);
    box->addLayout(modes);
    center = new QSplitter(Qt::Vertical);
    center->setChildrenCollapsible(false);
    view = new QScrollArea;
    view->setObjectName("canvasView");
    view->setAlignment(Qt::AlignCenter);
    canvas = new Canvas;
    canvas->setObjectName("canvas");
    view->setWidget(canvas);
    center->addWidget(view);
    center->addWidget(sourcePanel = sourcePane());
    center->setStretchFactor(0,1);
    center->setSizes({470,220});
    sourcePanel->hide();
    box->addWidget(center,1);
    connect(grid,&QCheckBox::toggled,canvas,&Canvas::setGrid);
    connect(tools,&QButtonGroup::idClicked,this,[this](int id){canvas->setTool(Canvas::Tool(id));});
    connect(plus,&QPushButton::clicked,this,[this]{zoom(canvas->scale()+1);});
    connect(minus,&QPushButton::clicked,this,[this]{zoom(canvas->scale()-1);});
    connect(zoomText,&QPushButton::clicked,this,[this]{zoom(0);});
    connect(canvas,&Canvas::requestZoom,this,[this](int delta,QPoint p){zoom(canvas->scale()+delta,p);});
    connect(canvas,&Canvas::requestPan,this,[this](QPoint delta){panTo(view,scrollPos(view)+delta);});
    connect(canvas,&Canvas::hovered,this,&Editor::updateInfo);
    connect(canvas,&Canvas::startEdit,this,[this]{painting=true;before.clear();strokeLayer=active();});
    connect(canvas,&Canvas::applyTool,this,&Editor::apply);
    connect(canvas,&Canvas::finishEdit,this,&Editor::finish);
    return mid;
}

QWidget *Editor::sourcePane()
{
    auto pane = new QWidget;
    pane->setObjectName("sourcePanel");
    auto box = new QVBoxLayout(pane);
    box->setContentsMargins(0,4,0,0);
    sourceTabs = new QTabBar;
    sourceTabs->setObjectName("sourceTabs");
    sourceTabs->addTab("Mary");
    sourceTabs->addTab("");
    translations.append([this]{sourceTabs->setTabText(1,t("Game text"));});
    external = button("Open externally","external");
    sourceBack = button("Back","sourceBack");
    sourceBack->setEnabled(false);
    auto close = button(""); close->setText("×");
    auto expand = button(""); expand->setText("↕"); bind(expand,"Expand editor","toolTip");
    box->addWidget(row({sourceTabs,nullptr,sourceBack,external,expand,close}));
    source = new SourceEdit;
    source->setObjectName("source");
    source->setMinimumHeight(92);
    bind(source,"Ctrl+click a symbol to follow it. Ctrl+F finds text. Ctrl+G jumps to a line.","toolTip");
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
    box->addWidget(source);
    connect(smaller,&QPushButton::clicked,this,[this]{source->scaleBy(-1);});
    connect(larger,&QPushButton::clicked,this,[this]{source->scaleBy(1);});
    connect(reset,&QPushButton::clicked,this,[this]{source->scaleBy(0);});
    connect(wrap,&QCheckBox::toggled,this,[this](bool on){
        source->setLineWrapMode(on?QPlainTextEdit::WidgetWidth:QPlainTextEdit::NoWrap);
    });
    connect(expand,&QPushButton::clicked,this,[this]{view->setVisible(view->isHidden());});
    connect(source,&SourceEdit::findRequested,this,[this,find]{
        if (source->textCursor().hasSelection()) find->setText(source->textCursor().selectedText());
        find->setFocus();
        find->selectAll();
    });
    auto search=[this,find](bool reverse){
        if (source->search(find->text(),reverse)) source->setFocus();
        else status->setText(t("Text not found"));
    };
    connect(source,&SourceEdit::nextRequested,this,search);
    connect(find,&QLineEdit::returnPressed,this,[search]{search(false);});
    connect(next,&QPushButton::clicked,this,[search]{search(false);});
    connect(prev,&QPushButton::clicked,this,[search]{search(true);});
    connect(source,&SourceEdit::lineRequested,this,[line]{line->setFocus();line->selectAll();});
    connect(source,&QPlainTextEdit::blockCountChanged,line,&QSpinBox::setMaximum);
    connect(source,&QPlainTextEdit::cursorPositionChanged,this,[this,line]{
        QSignalBlocker guard(line);
        line->setValue(source->textCursor().blockNumber()+1);
    });
    connect(line,&QSpinBox::valueChanged,this,[this,line](int n){if (line->hasFocus()) source->goToLine(n);});
    connect(sourceTabs,&QTabBar::currentChanged,this,[this]{
        if (leaveSource()) readSource();
        else { QSignalBlocker guard(sourceTabs); sourceTabs->setCurrentIndex(loadedTab); }
    });
    connect(close,&QPushButton::clicked,this,[this,pane]{
        if (!leaveSource()) return;
        pane->hide();
        view->show();
    });
    connect(external,&QPushButton::clicked,this,[this]{
        if (!sourcePath.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(sourcePath));
    });
    connect(sourceBack,&QPushButton::clicked,this,[this]{
        if (viewedScripts.size()<2 || !leaveSource()) return;
        viewedScripts.removeLast();
        displayScript(viewedScripts.last(),false);
    });
    connect(source,&SourceEdit::follow,this,[this](const QString &symbol){
        if (project.scripts().contains(symbol) &&
            (viewedScripts.isEmpty() || symbol!=viewedScripts.last())) displayScript(symbol);
    });
    return pane;
}

bool Editor::leaveSource()
{
    if (!source->modified()) return true;
    auto reply=QMessageBox::question(this,t("Unsaved changes"),
        t("Save changes to %1?").arg(QFileInfo(sourcePath).fileName()),
        QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
    if (reply==QMessageBox::Cancel) return false;
    try {
        if (reply==QMessageBox::Save) source->save();
        else source->openFile({},{});
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
        return false;
    }
    return true;
}

void Editor::editActions()
{
    undoButton->setEnabled(source->hasFocus()?source->document()->isUndoAvailable():
        !previewing && edits.canUndo());
    redoButton->setEnabled(source->hasFocus()?source->document()->isRedoAvailable():
        !previewing && edits.canRedo());
}

QWidget *Editor::inspector()
{
    auto right = new QWidget;
    right->setObjectName("right");
    right->setMinimumWidth(286);
    auto box = new QVBoxLayout(right);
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
    }
    box->addWidget(row({label("Visible"),visible[0],visible[1],visible[2],nullptr,palette},4));
    selected = label("");
    selected->setObjectName("caption");
    box->addWidget(selected);
    tabs = new QTabWidget; tabs->setObjectName("tabs");
    box->addWidget(tabs,1);
    auto tiles = new QWidget;
    auto tileBox = new QVBoxLayout(tiles);
    tileBox->setContentsMargins(0,8,0,0);
    bank = new QComboBox;
    bank->setObjectName("bank");
    for (int i=1; i<=15; ++i) bank->addItem(number(i),i);
    flipX = new QCheckBox; bind(flipX,"Flip H"); flipX->setObjectName("flipX");
    flipY = new QCheckBox; bind(flipY,"Flip V"); flipY->setObjectName("flipY");
    tileBox->addWidget(row({label("Bank"),bank,nullptr,flipX,flipY}));
    brushInfo = label("");
    tileBox->addWidget(brushInfo);
    sheet = new QScrollArea;
    sheet->setAlignment(Qt::AlignHCenter|Qt::AlignTop);
    atlas = new Canvas;
    atlas->setObjectName("atlas");
    atlas->setScale(2);
    sheet->setWidget(atlas);
    tileBox->addWidget(sheet,1);
    assetInfo = label("");
    assetInfo->setWordWrap(true);
    assetInfo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    tileBox->addWidget(assetInfo);
    tabs->addTab(tiles,"");
    auto eventPage = new QWidget;
    auto eventBox = new QVBoxLayout(eventPage);
    eventBox->setContentsMargins(0,8,0,0);
    terrain = new QComboBox; terrain->setObjectName("terrain");
    terrain->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    eventBox->addWidget(label("Terrain brush"));
    eventBox->addWidget(terrain);
    eventInfo = label("");
    eventInfo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    eventInfo->setWordWrap(true);
    eventBox->addWidget(eventInfo);
    events = new QTreeWidget; events->setObjectName("events");
    events->setColumnCount(2);
    events->setRootIsDecorated(false);
    events->setColumnWidth(0,76);
    eventBox->addWidget(events,1);
    tabs->addTab(eventPage,"");
    connect(sceneList,&QTreeWidget::currentItemChanged,this,&Editor::describeScene);
    connect(sceneList,&QTreeWidget::itemChanged,this,[this](QTreeWidgetItem *item) {
        QSignalBlocker guard(sceneList);
        const int i=sceneList->indexOfTopLevelItem(item);
        if (i<0) return;
        const auto &patch=scenes.patches.at(i);
        if (item->checkState(0)==Qt::Checked) {
            for (int j=0;j<scenes.patches.size();++j)
                if (i!=j && scenes.patches[j].group==patch.group)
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
        tabs->setTabText(0,t("Tiles"));
        tabs->setTabText(1,t("Terrain & events").replace("&","&&"));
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
    box->addWidget(row({scripts,show}));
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
    connect(layer,&QButtonGroup::idToggled,this,[this](int,bool checked){if (checked) updateLayer();});
    connect(tabs,&QTabWidget::currentChanged,this,[this](int index){
        if (!index && active()==-1) layer->button(0)->setChecked(true);
    });
    connect(terrain,&QComboBox::activated,this,[this]{
        layer->button(3)->setChecked(true);
        tools->button(Canvas::Paint)->click();
    });
    connect(palette,&QComboBox::currentIndexChanged,this,[this]{render(); updateBrush();});
    connect(overlay,&QButtonGroup::idToggled,this,[this](int,bool on){if (on) updateMarks();});
    connect(bank,&QComboBox::currentIndexChanged,this,&Editor::updateBrush);
    for (auto b : {flipX,flipY}) connect(b,&QCheckBox::toggled,this,&Editor::updateBrush);
    for (auto b : visible) connect(b,&QCheckBox::toggled,this,&Editor::render);
    connect(atlas,&Canvas::applyTool,this,[this](QPoint p,Canvas::Tool){
        int id = p.y()*16+p.x();
        if (id>=project.map.tileCount || id==NoTile) return;
        brush=id;
        updateBrush();
        if (!tools->button(Canvas::Fill)->isChecked()) tools->button(Canvas::Paint)->click();
    });
    return right;
}

void Editor::translate()
{
    t.set(languageBox->currentData().toString());
    for (const auto &fn : translations) fn();
    listScenes();
    if (project.map.name.isEmpty()) {
        status->setText(t("Open a FoMT source folder to begin."));
        return;
    }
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

bool Editor::openProject(const QString &folder,const QString &region,const QString &map)
{
    if (!project.root.isEmpty() && QDir(folder).canonicalPath()==project.root
        && region.toLower()!=project.region && (map.isEmpty() || map==project.map.name))
        return switchRegion(region.toLower());
    if (!canLeave()) return false;
    try {
        Project p;
        p.open(folder,region);
        p.load(map.isEmpty() ? p.names.value(0) : map);
        project = std::move(p);
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
        return false;
    }
    QSettings().setValue("root",project.root);
    QSettings().setValue("region",project.region);
    QSignalBlocker guard(regionBox);
    regionBox->setCurrentText(project.region.toUpper());
    choicesByMap.clear();
    refresh(true);
    return true;
}

void Editor::rescan()
{
    if (project.root.isEmpty()) { chooseProject(); return; }
    switchRegion(project.region);
}

bool Editor::switchRegion(const QString &region)
{
    if (!canLeave()) return false;
    // Capture identifiers before any list or document is rebuilt. UI labels and row
    // offsets are deliberately excluded from the identity of an event or scene.
    const QString name=project.map.name;
    const auto event=eventKey();
    const auto scriptHistory=viewedScripts;
    const auto script=scripts->currentText();
    const bool reading=!sourcePanel->isHidden() && !scriptHistory.isEmpty();
    const auto page=sourceTabs->currentIndex();
    const auto location=(pendingCursor==source->textCursor().position() && !source->modified())
        ? pendingPosition : source->position(page==1);
    const auto filter=search->text();
    const auto point=canvas->selected();
    const auto scroll=scrollPos(view);
    const auto mapsOffset=maps->verticalScrollBar()->value();
    const auto panelSizes=center->sizes();
    const bool expanded=view->isHidden();
    const int previous=layer->checkedId(),mode=overlay->checkedId(),tab=tabs->currentIndex();
    const int tile=brush, operation=tools->checkedId();
    bool shown[3];
    for (int i=0;i<3;++i) shown[i]=visible[i]->isChecked();
    const int sceneIndex=sceneList->indexOfTopLevelItem(sceneList->currentItem());
    const auto focusedScene=sceneIndex>=0?scenes.patches[sceneIndex].symbol:QString();
    const auto prior=history;
    Project next;
    try {
        next.open(project.root,region);
        next.load(next.names.contains(name)?name:next.names.first());
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
        return false;
    }
    project=std::move(next);
    const QSignalBlocker regionGuard(regionBox);
    regionBox->setCurrentText(project.region.toUpper());
    QSettings().setValue("region",project.region);
    refresh(true);
    QStringList notices;
    for (const auto &place:prior)
        if (project.names.contains(place.map)) history.append(place);
    backButton->setEnabled(!history.isEmpty());
    if (project.map.name==name) {
        search->setText(filter);
        maps->verticalScrollBar()->setValue(mapsOffset);
        QStringList unmatched=choicesByMap.value(name);
        for (int i=0;i<scenes.patches.size();++i) {
            const auto &symbol=scenes.patches[i].symbol;
            unmatched.removeAll(symbol);
            if (symbol==focusedScene) sceneList->setCurrentItem(sceneList->topLevelItem(i));
        }
        if (!unmatched.isEmpty()) notices<<t("Missing scene: %1").arg(unmatched.join(", "));
        if (layer->button(previous)->isEnabled()) layer->button(previous)->setChecked(true);
        for (int i=0;i<3;++i) visible[i]->setChecked(shown[i] && visible[i]->isEnabled());
        overlay->button(mode)->setChecked(true);
        tabs->setCurrentIndex(tab);
        if (tile<project.map.tileCount) brush=tile;
        updateBrush();
        if (tools->button(operation) && tools->button(operation)->isEnabled())
            tools->button(operation)->click();
        inspect(point);
        missingEvent=event;
        updateEvents();
        if (!missingEvent.isEmpty()) notices<<t("Missing event: %1").arg(event.section('/',1));
    } else notices<<t("Layout removed")+" "+name;

    if (reading) {
        viewedScripts=scriptHistory;
        sourceBack->setEnabled(viewedScripts.size()>1);
        sourcePanel->show();
        view->setVisible(!expanded);
        if (!expanded) center->setSizes(panelSizes);
        const QSignalBlocker guard(sourceTabs);
        sourceTabs->setCurrentIndex(page);
        readSource();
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

bool Editor::navigate(const QString &name, bool remember)
{
    if (name==project.map.name) return true;
    if (!canLeave()) return false;
    try {
        Project next = project;
        next.load(name);
        if (remember) history.append({project.map.name,canvas->selected(),scrollPos(view)});
        project = std::move(next);
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
        return false;
    }
    refresh(false);
    return true;
}

void Editor::back()
{
    if (history.isEmpty()) return;
    const Place place = history.last();
    if (!navigate(place.map,false)) return;
    history.removeLast();
    search->clear();
    backButton->setEnabled(!history.isEmpty());
    inspect(place.cell);
    panTo(view,place.offset);
}

void Editor::refresh(bool newProject)
{
    events->clear();
    missingEvent.clear();
    pendingCursor=-1;
    previewing=false;
    preview={};
    canvas->setImage({},true);
    scenes=Scenes::read(project);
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
        const bool first=!choicesByMap.contains(name);
        for (int i=0;i<scenes.patches.size();++i) {
            const auto &patch=scenes.patches[i];
            bool on=first ? ((name=="farm" || name=="farm_winter") && patch.label=="Level 0")
                          : choicesByMap.value(name).contains(patch.symbol);
            sceneList->topLevelItem(i)->setCheckState(0,on?Qt::Checked:Qt::Unchecked);
        }
        if (first) rememberScenes();
    }
    workspace->setEnabled(true);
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
            auto it = new QTreeWidgetItem(maps,{number(i).rightJustified(2,'0'),pretty(name)});
            it->setData(1,Qt::UserRole,name);
            it->setForeground(0,QColor("#759289"));
            it->setToolTip(1,name);
        }
        scripts->clear();
        scripts->addItems(project.scripts());
    }
    scripts->setCurrentIndex(-1);
    scripts->lineEdit()->clear();
    source->openFile({},{});
    view->show();
    viewedScripts.clear();
    sourcePanel->hide();
    backButton->setEnabled(!history.isEmpty());
    selectMap();
    mapTitle->setText(pretty(m.name));
    mapTitle->setToolTip(m.name);
    sizeInfo->setText(number(m.width)+" × "+number(m.height));
    baseline = m;
    edits.clear();
    updateDirty();
    brush = 0;
    for (int i=0; i<3; ++i) {
        QSignalBlocker guard(visible[i]);
        const bool present = !m.layers.value(i).isEmpty();
        visible[i]->setChecked(present);
        visible[i]->setEnabled(present);
        visible[i]->setToolTip(m.layers.value(i));
        layer->button(i)->setEnabled(present);
    }
    layer->button(3)->setEnabled(!m.grid.isEmpty());
    canvas->setImage({},true);
    layer->button(0)->setChecked(true);
    tools->button(Canvas::Inspect)->click();
    overlay->button(0)->setChecked(true);
    render();
    updateLayer();
    zoom(canvas->scale());
    panTo(view,{0,0});
    previewScenes();
    updateBrush();
    updateInfo({-1,-1});
}

void Editor::selectMap()
{
    QSignalBlocker guard(maps);
    auto it = maps->topLevelItem(project.names.indexOf(project.map.name));
    maps->setCurrentItem(it);
    if (it) maps->scrollToItem(it);
}

void Editor::updateMaps()
{
    QString key = pretty(search->text().trimmed());
    for (int i=0;i<maps->topLevelItemCount();++i) {
        auto it = maps->topLevelItem(i);
        it->setHidden(!it->text(1).contains(key,Qt::CaseInsensitive) && !it->text(0).contains(key));
    }
}

void Editor::displayScript(const QString &symbol, bool remember)
{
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
    sourceBack->setEnabled(viewedScripts.size()>1);
    scripts->setCurrentText(name);
    sourcePanel->show();
    QSignalBlocker guard(sourceTabs);
    sourceTabs->setCurrentIndex(0);
    readSource();
}

void Editor::readSource()
{
    pendingCursor=-1;
    if (viewedScripts.isEmpty()) return;
    const auto name = viewedScripts.last();
    try {
        sourcePath = sourceTabs->currentIndex() ? project.textPath(name) : project.scriptPath(name);
    } catch (const std::exception &e) {
        sourcePath.clear();
        status->setText(QString::fromUtf8(e.what()));
    }
    source->setToolTip(sourcePath);
    external->setEnabled(!sourcePath.isEmpty());
    loadedTab=sourceTabs->currentIndex();
    try {
        source->openFile(sourcePath,t("No source for this region"));
        if (!loadedTab && !sourcePath.isEmpty()) {
            source->goToLine(project.scriptLine(name));
            QTextEdit::ExtraSelection focus;
            focus.cursor=source->textCursor();
            focus.format.setProperty(QTextFormat::FullWidthSelection,true);
            focus.format.setBackground(QColor("#d9f3e5"));
            source->setExtraSelections({focus});
        }
        if (!source->isReadOnly()) source->setFocus();
    } catch (const std::exception &e) {
        showError(QString::fromUtf8(e.what()));
    }
    updateDirty();
}

QString Editor::eventKey() const
{
    const auto *it=events->currentItem();
    return it?it->data(1,Qt::UserRole+1).toString():missingEvent;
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
    if (restore) {
        events->setCurrentItem(restore);
        events->verticalScrollBar()->setValue(offset);
        events->scrollToItem(restore,QAbstractItemView::EnsureVisible);
    }
    missingEvent=restore?QString():previous;
    if (old>=0 && old<terrain->count()) terrain->setCurrentIndex(old);
    eventInfo->setText(m.grid.isEmpty()?t("No terrain grid"):t("Double-click a trigger to read its script."));
    if (canvas->inBounds(canvas->selected())) inspect(canvas->selected());
}

void Editor::inspect(QPoint pos,bool reveal)
{
    if (!canvas->inBounds(pos)) return;
    canvas->select(pos);
    updateInfo(pos);
    const auto &m=displayed();
    if (m.grid.isEmpty()) return;
    const int index=m.grid.at(pos.y()*m.width+pos.x());
    const auto &a=m.attributes.at(index);
    QString info = number(pos.x())+", "+number(pos.y())+"  ·  "+terrain->itemText(index);
    eventInfo->setText(info);
    if (reveal && (!a.step.isEmpty() || !a.interact.isEmpty())) {
        tabs->setCurrentIndex(1);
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
    tabs->setCurrentIndex(isTerrain?1:0);
    if (isTerrain && !overlay->checkedId()) overlay->button(4)->setChecked(true);
    tools->button(Canvas::Erase)->setEnabled(!isTerrain && !previewing);
    if (isTerrain && tools->checkedId()==Canvas::Erase) tools->button(Canvas::Inspect)->click();
    updateInfo(canvas->selected());
}

void Editor::updateBrush()
{
    if (project.map.name.isEmpty()) return;
    const int b = bank->currentData().toInt();
    atlas->setImage(project.atlas(palette->currentIndex(),b));
    atlas->select({brush%16,brush/16});
    brushInfo->setText(t("Tile")+" "+number(brush)+"    "+hex(brush|(b<<12)|(flipX->isChecked()<<10)|(flipY->isChecked()<<11)));
    const auto &m = project.map;
    const auto refs=project.users(m.tiles);
    const QString files=QFileInfo(m.tiles).fileName()+"\n"+QFileInfo(m.palettes.value(palette->currentIndex())).fileName();
    assetInfo->setText(t("Used by %1 layouts").arg(refs.size())+"\n"+files);
    assetInfo->setToolTip(m.tiles+"\n"+refs.join("\n"));
}

void Editor::updateMarks()
{
    const auto &m = displayed();
    const int mode=overlay->checkedId();
    if (m.grid.isEmpty() || mode==0) {canvas->setMarks({});return;}
    QImage mask(m.width,m.height,QImage::Format_ARGB32);
    mask.fill(Qt::transparent);
    for (int i=0; i<m.grid.size(); ++i) {
        const auto &a=m.attributes.at(m.grid.at(i));
        QRgb color=0;
        if ((mode==1 || mode==4) && a.blocked) color=qRgba(230,50,64,104);
        if ((mode==3 || mode==4) && a.water) color=qRgba(42,136,255,152);
        if (mode==2 || mode==4) {
            if (!a.interact.isEmpty()) color=qRgba(255,190,21,165);
            if (!a.step.isEmpty()) color=qRgba(152,74,235,171);
        }
        mask.setPixel(i%m.width,i/m.width,color);
    }
    canvas->setMarks(mask);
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
    panTo(view,anchor*(double(canvas->scale())/previous)-fixed);
    zoomText->setText(number(canvas->scale()*100)+"%");
}

void Editor::render()
{
    if (project.map.name.isEmpty()) return;
    int mask=0;
    for (int i=0;i<3;++i) if (visible[i]->isChecked()) mask|=1<<i;
    canvas->setImage((previewing?preview:project).render(palette->currentIndex(),mask));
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
    if (mode==Canvas::Pick) {
        if (z<0) terrain->setCurrentIndex(old);
        else if ((old&NoTile)==NoTile) {
            tools->button(Canvas::Erase)->click();
            inspect(p);
            return;
        } else if ((old>>12)==0) {
            status->setText(t("Bank 0 is external. Choose a local bank."));
            return;
        } else {
            brush=old&NoTile;
            flipX->setChecked(old&0x400);
            flipY->setChecked(old&0x800);
            bank->setCurrentIndex((old>>12)-1);
            tabs->setCurrentIndex(0);
            updateBrush();
            sheet->ensureVisible((brush%16)*16+8,(brush/16)*16+8);
        }
        inspect(p);
        tools->button(Canvas::Paint)->click();
        return;
    }
    if (z>=0 && !visible[z]->isChecked()) {
        status->setText(t("Show the active layer before painting."));
        return;
    }
    const int next=z<0 ? terrain->currentIndex() : mode==Canvas::Erase ? NoTile :
        brush|(bank->currentData().toInt()<<12)|(flipX->isChecked()<<10)|(flipY->isChecked()<<11);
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
    edits.push(new Stroke([this,z,after,prior=before](bool redo){
        const auto &data=redo?after:prior;
        for (auto it=data.cbegin();it!=data.cend();++it) assign(z,it.key(),it.value());
        if (z<0) updateEvents();
        updateDirty();
        updateInfo(canvas->selected());
        queueRender();
    }));
    before.clear();
}

bool Editor::dirty(int channel) const
{
    return channel<0?baseline.grid!=project.map.grid:baseline.cells[channel]!=project.map.cells[channel];
}

void Editor::updateDirty()
{
    int count=source->modified()?1:0;
    for (int i=-1;i<3;++i) count+=dirty(i);
    saveButton->setEnabled(count>0);
    changed->setText(count?t("%1 modified files").arg(count):QString());
    setWindowTitle((count?"* ":"")+project.map.name+"  ·  fomtmap");
}

bool Editor::save()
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
        source->save();
        for (int channel=-1;channel<3;++channel) {
            if (!dirty(channel)) continue;
            project.save(channel);
            if (channel==-1) baseline.grid=m.grid;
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

bool Editor::canLeave()
{
    if (painting) return false;
    if (!saveButton->isEnabled()) return true;
    const auto answer=QMessageBox::question(this,t("Unsaved changes"),t("Save changes to %1?").arg(project.map.name),
        QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
    return answer==QMessageBox::Discard || (answer==QMessageBox::Save && save());
}

void Editor::showError(const QString &message)
{
    QMessageBox::critical(this,t("Project error"),message);
}

void Editor::closeEvent(QCloseEvent *event)
{
    if (canLeave()) event->accept();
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
        it->setText(1,t(p.label));
        it->setToolTip(0,p.condition);
        it->setToolTip(1,p.declaration);
    }
    baseButton->setEnabled(previewing);
    describeScene();
    if (!project.map.name.isEmpty())
        mapTitle->setText(pretty(project.map.name)+(previewing?"  ·  "+t("Preview"):""));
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
        if (sceneList->topLevelItem(i)->checkState(0)==Qt::Checked) saved.append(scenes.patches[i].symbol);
}

void Editor::previewScenes()
{
    QList<int> selectedPatches;
    for (int i=0;i<scenes.patches.size();++i)
        if (sceneList->topLevelItem(i)->checkState(0)==Qt::Checked) selectedPatches.append(i);
    previewing=!selectedPatches.isEmpty();
    if (previewing) {
        preview=project;
        preview.map=scenes.compose(project.map,selectedPatches);
        tools->button(Canvas::Inspect)->click();
    } else preview={};
    baseButton->setEnabled(previewing);
    for (auto op : {Canvas::Paint,Canvas::Pick,Canvas::Erase,Canvas::Fill})
        tools->button(op)->setEnabled(!previewing && !(op==Canvas::Erase && active()==-1));
    editActions();
    atlas->setEnabled(!previewing);
    mapTitle->setText(pretty(project.map.name)+(previewing?"  ·  "+t("Preview"):""));
    updateEvents();
    updateInfo(canvas->selected());
    render();
}
