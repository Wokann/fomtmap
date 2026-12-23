#include "editor.h"
#include "scriptformat.h"
#include <QtWidgets>

bool Editor::prepareRegistration()
{
    if (painting || !closeRoute()) return false;
    if (!saveButton->isEnabled()) return true;
    return QMessageBox::question(this,t("Unsaved changes"),t("Save changes to %1?").arg(project.map.name),
        QMessageBox::Save|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Save && save();
}

void Editor::extendLayout()
{
    if (project.map.name.isEmpty()) return;
    const int w=project.map.width,h=project.map.height;
    QDialog dialog(this);
    dialog.setWindowTitle(t("Expand map")+" · "+project.map.name);
    dialog.setObjectName("extendDialog");
    auto form=new QFormLayout(&dialog);
    auto note=[&](QString text){
        auto label=new QLabel(text);
        label->setMinimumWidth(410);
        label->setWordWrap(true);
        form->addRow(label);
        return label;
    };
    note(t("Affected layouts: %1").arg(project.extensionGroup().join(", ")));
    note(t("Extend right and down in 8 px tiles. Existing coordinates stay fixed."));
    const bool git=project.hasExtensionGit();
    auto backup=note(git?t("Git will back up saved files, including uncommitted edits. Use Map → Undo expansion to restore them."):t("No Git working tree detected. Expansion cannot be undone without Git. Back up the project first."));
    backup->setObjectName("expansionBackup");
    backup->setStyleSheet(git?"color:#166957":"color:#ab3014;font-weight:bold");
    auto spin=[&](QString key,QString id,int value){
        auto input=new QSpinBox;
        input->setObjectName(id);
        input->setRange(value,qMax(value,Project::mapCapacity));
        input->setValue(value);
        form->addRow(t(key),input);
        return input;
    };
    auto width=spin("Width in tiles","newWidth",w);
    auto height=spin("Height in tiles","newHeight",h);
    auto terrain=new QComboBox;
    terrain->addItems({t("Blocked"),t("Walkable")});
    form->addRow(t("New terrain"),terrain);
    auto stats=note("");
    auto warning=note("");
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto apply=buttons->addButton(t("Expand and save"),QDialogButtonBox::AcceptRole);
    apply->setObjectName("applyExtension");
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    form->addRow(buttons);
    auto update=[&]{
        const int x=width->value(),y=height->value();
        const auto problem=project.extensionIssue(x,y);
        stats->setText(t("%1 × %2  →  +%3 right, +%4 down. %5 × %6 px, %7 tiles. Max width at this height: %8. Max height at this width: %9.").arg(w).arg(h).arg(x-w).arg(y-h).arg(x*8).arg(y*8)
                       .arg(x*y).arg((Project::mapCapacity-1)/(y+1)).arg((Project::mapCapacity-1)/x-1));
        warning->setText(t(problem.isEmpty()?QString("Writes directly to source. Check exits, routes and dynamic scenes after rebuilding."):problem));
        warning->setStyleSheet(problem.isEmpty()?"color:#166957":"color:#a04b18");
        for (auto label:{stats,warning})
            label->setMinimumHeight(label->heightForWidth(label->minimumWidth())+4);
        apply->setEnabled(problem.isEmpty());
    };
    for (auto input:{width,height}) connect(input,&QSpinBox::valueChanged,&dialog,update);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    update();
    if (!dialog.exec() || !prepareRegistration()) return;
    try {
        const QPoint scroll(view->horizontalScrollBar()->value(),view->verticalScrollBar()->value());
        project.extendLayout(width->value(),height->value(),terrain->currentIndex()==0,git);
        refresh(true);
        view->horizontalScrollBar()->setValue(scroll.x());
        view->verticalScrollBar()->setValue(scroll.y());
        status->setText(t(git?"Saved and verified. Map → Undo expansion restores the Git backup.":"Saved and verified"));
        canvas->setFocus();
    } catch (const std::exception &e) { showError(t(QString::fromUtf8(e.what()))); }
}

void Editor::restoreExtension(bool redo)
{
    const auto size=redo?largerLayout:smallerLayout;
    if (size.isEmpty() || painting) return;
    const auto title=t(redo?"Redo expansion":"Undo expansion");
    const auto text=t("%1: %2 × %3 → %4 × %5. Restore the affected files from the Git backup? Later changes to these files will block restoration.").arg(project.extensionGroup().join(", "))
        .arg(project.map.width).arg(project.map.height).arg(size.width()).arg(size.height());
    if (QMessageBox::question(this,title,text,QMessageBox::Yes|QMessageBox::Cancel,
                              QMessageBox::Cancel)!=QMessageBox::Yes || !prepareRegistration()) return;
    try {
        project.restoreExtension(redo);
        refresh(true);
        canvas->setFocus();
        status->setText(t("Saved and verified"));
    } catch (const std::exception &e) {
        const auto reason=QString::fromUtf8(e.what());
        showError(t("Cannot restore expansion")+"\n"+t(reason.section('\n',0,0))+
                  (reason.contains('\n')?"\n"+reason.section('\n',1):QString()));
    }
}

void Editor::manageLocation()
{
    const auto &sources=project.mapSources;
    if (sources.locations.isEmpty()) return;
    QDialog dialog(this);
    dialog.setWindowTitle(t("Location layouts"));
    auto form=new QFormLayout(&dialog);
    auto place=new QComboBox;
    place->setObjectName("locationToken");
    place->addItems(sources.locations);
    place->setCurrentText(project.locationForLayout(project.map.name));
    form->addRow(t("Location"),place);
    auto file=new QLabel;
    file->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(file);
    auto fields=new QFormLayout;
    form->addRow(fields);
    QMap<int,QComboBox*> boxes;
    auto populate=[&]{
        const auto token=place->currentText();
        file->setText(sources.locationPaths.value(token));
        boxes.clear();
        while (fields->rowCount()) fields->removeRow(0);
        auto add=[&](int id,QString title,QString selected){
            auto box=new QComboBox;
            box->setObjectName("layoutChoice"+QString::number(id));
            box->addItems(project.names);
            box->setCurrentText(selected);
            fields->addRow(title,box);
            boxes.insert(id,box);
        };
        add(0,t("Base layout"),sources.regular.value(token));
        if (sources.winter.contains(token)) add(-1,t("Winter"),sources.winter.value(token));
        const auto levels=sources.levels.value(token);
        for (auto it=levels.begin();it!=levels.end();++it)
            add(it.key(),t("Upgrade %1").arg(it.key()),it.value());
    };
    populate();
    connect(place,&QComboBox::currentTextChanged,&dialog,populate);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if (!dialog.exec() || !prepareRegistration()) return;
    const auto token=place->currentText();
    QMap<int,QString> levels;
    for (auto it=boxes.begin();it!=boxes.end();++it)
        if (it.key()>0) levels.insert(it.key(),it.value()->currentText());
    try {
        project.redirectLocation(token,boxes.value(0)->currentText(),
            boxes.contains(-1)?boxes.value(-1)->currentText():QString(),levels);
        refresh(true);
    } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
}

void Editor::manageLayout(bool remove)
{
    if (project.root.isEmpty()) return;
    QString name;
    if (remove) {
        if (QMessageBox::question(this,t("Remove layout"),t("Unregister %1 and keep files?").arg(project.map.name),
                QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes) return;
    } else {
        name=QInputDialog::getText(this,t("Duplicate layout"),t("New base layout name")).trimmed();
        if (name.isEmpty()) return;
    }
    if (!prepareRegistration()) return;
    try {
        if (remove) project.removeLayout();
        else project.duplicateLayout(name);
        refresh(true);
        status->setText(remove?t("Layout removed"):t("Layout only"));
    } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
}

QString Editor::createEvent()
{
    if (project.root.isEmpty()) return {};
    QDialog dialog(this);
    dialog.setWindowTitle(t("New event"));
    dialog.setObjectName("createEvent");
    auto form=new QFormLayout(&dialog);
    auto name=new QLineEdit;
    name->setObjectName("eventName");
    name->setPlaceholderText("GardenEntrance");
    name->setValidator(new QRegularExpressionValidator(QRegularExpression("[A-Za-z][A-Za-z0-9_]{0,47}"),name));
    form->addRow(t("Event name"),name);
    auto kind=new QComboBox;
    kind->setObjectName("eventTemplate");
    kind->addItems({t("Dialogue"),t("Map transition")});
    form->addRow(t("Template"),kind);
    auto panel=new QWidget;
    auto destination=new QHBoxLayout(panel);
    destination->setContentsMargins(0,0,0,0);
    auto fields=new QFormLayout;
    destination->addLayout(fields,1);
    fields->setContentsMargins(0,0,0,0);
    form->addRow(panel);
    auto target=new QComboBox;
    target->setObjectName("warpTarget");
    QFile constants(ScriptFormat::constants(project.root,"maps"));
    if (constants.open(QIODevice::ReadOnly)) {
        auto body=QString::fromUtf8(constants.readAll());
        QRegularExpression token(R"(\b(MAP_[A-Z0-9_]+)\s*=)");
        for (auto i=token.globalMatch(body);i.hasNext();) {
            const auto key=i.next().captured(1);
            if (project.names.contains(key.mid(4).toLower()) && !key.endsWith("_WINTER"))
                target->addItem(key);
        }
    }
    target->setCurrentText(npcMap);
    fields->addRow(t("Destination"),target);
    auto x=new QSpinBox;
    auto y=new QSpinBox;
    x->setObjectName("warpX");
    y->setObjectName("warpY");
    fields->addRow("X (px)",x);
    fields->addRow("Y (px)",y);
    auto facing=new QComboBox;
    facing->addItems({"FACING_DOWN","FACING_UP","FACING_LEFT","FACING_RIGHT"});
    fields->addRow(t("Facing"),facing);
    auto door=new QCheckBox(t("Door sound"));
    auto horse=new QCheckBox(t("Move ridden horse"));
    door->setObjectName("warpDoor");
    horse->setObjectName("warpHorse");
    fields->addRow(door);
    fields->addRow(horse);
    struct Picker:QLabel {
        std::function<void(QPoint)> pick;
        void mousePressEvent(QMouseEvent *e) override { if (pick) pick(e->pos()); }
    };
    auto picture=new Picker;
    picture->setCursor(Qt::CrossCursor);
    picture->setObjectName("warpMap");
    destination->addWidget(picture,0,Qt::AlignCenter);
    auto preview=new QPlainTextEdit;
    preview->setReadOnly(true);
    preview->setObjectName("eventPreview");
    preview->setMinimumSize(530,120);
    preview->setMaximumHeight(155);
    form->addRow(preview);
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto note=new QLabel(t("Registration takes effect immediately"));
    note->setWordWrap(true);
    form->addRow(note);
    form->addRow(buttons);
    QImage image;
    auto params=[&]{
        return Project::Warp{kind->currentIndex()?target->currentText():QString(),facing->currentText(),
                             QPoint(x->value(),y->value()),door->isChecked(),horse->isChecked()};
    };
    auto update=[&]{
        const bool warp=kind->currentIndex();
        panel->setVisible(warp);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(name->hasAcceptableInput() && (!warp || !image.isNull()));
        if (warp && image.isNull()) { preview->clear(); return; }
        preview->setPlainText(project.eventBody(params()).replace("%1","gText_…_"+name->text()));
        if (warp) {
            auto pixmap=QPixmap::fromImage(image.scaled(320,220,Qt::KeepAspectRatio));
            QPainter painter(&pixmap);
            QPoint p(x->value()*pixmap.width()/image.width(),y->value()*pixmap.height()/image.height());
            painter.setPen(QPen(Qt::black,4));
            painter.drawEllipse(p,6,6);
            painter.setPen(QPen(Qt::yellow,2));
            painter.drawEllipse(p,6,6);
            painter.end();
            picture->setFixedSize(pixmap.size());
            picture->setPixmap(pixmap);
        }
        form->activate();
    };
    auto load=[&]{
        image={};
        if (!target->currentText().isEmpty()) {
            try {
                Project dest=project;
                dest.load(project.layoutForMap(target->currentText()));
                image=dest.render(0);
            } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
        }
        picture->clear();
        x->setMaximum(qMax(0,image.width()-1));
        y->setMaximum(qMax(0,image.height()-1));
        x->setValue(image.width()/2);
        y->setValue(image.height()/2);
        update();
    };
    picture->pick=[&](QPoint p){
        x->setValue(p.x()*image.width()/picture->width());
        y->setValue(p.y()*image.height()/picture->height());
    };
    connect(name,&QLineEdit::textChanged,&dialog,update);
    connect(kind,&QComboBox::currentIndexChanged,&dialog,load);
    connect(target,&QComboBox::currentIndexChanged,&dialog,load);
    connect(facing,&QComboBox::currentIndexChanged,&dialog,update);
    for (auto spin:{x,y}) connect(spin,&QSpinBox::valueChanged,&dialog,update);
    for (auto flag:{door,horse}) connect(flag,&QCheckBox::toggled,&dialog,update);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    update();
    dialog.resize(790,575);
    if (!dialog.exec() || (!prepareRegistration())) return {};
    try {
        auto symbol=project.newEvent(name->text(),params());
        refresh(true);
        displayScript(symbol);
        auto matches=allEvents->findItems(symbol.mid(12),Qt::MatchExactly);
        if (!matches.isEmpty()) allEvents->setCurrentItem(matches.first());
        return symbol;
    } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
    return {};
}

void Editor::removeEvent()
{
    if (!allEvents->currentItem()) return;
    auto symbol=allEvents->currentItem()->data(0,Qt::UserRole).toString();
    if (QMessageBox::question(this,t("Delete event"),t("Archive %1 and reserve ID?").arg(symbol),
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes) return;
    if (!prepareRegistration()) return;
    try {
        project.removeEvent(symbol);
        refresh(true);
    } catch (const std::exception &e) { showError(QString::fromUtf8(e.what())); }
}

void Editor::unbindEvent(bool global)
{
    auto item=(global?allEvents:events)->currentItem();
    if (!item || previewing || project.map.grid.isEmpty()) { status->setText(t("Select a cell first")); return; }
    const auto symbol=item->data(global?0:1,Qt::UserRole).toString();
    const auto kind=global?QString():item->data(1,Qt::UserRole+1).toString().section('/',0,0);
    auto &map=project.map;
    const int filter=global?-1:map.grid.at(item->data(0,Qt::UserRole).toInt());
    QHash<int,Terrain> replacements;
    int count=0;
    for (int n:map.grid) {
        if (filter>=0 && n!=filter) continue;
        auto a=map.attributes.at(n);
        if ((global || kind=="Step") && a.step==symbol) a.step.clear();
        if ((global || kind=="Use") && a.interact==symbol) a.interact.clear();
        if (a.step==map.attributes[n].step && a.interact==map.attributes[n].interact) continue;
        replacements.insert(n,a);
        ++count;
    }
    if (!count) { status->setText(t("No binding here")); return; }
    if (QMessageBox::question(this,t("Unbind"),t("Unbind %1 cells?").arg(count),
            QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes) return;
    const auto old=map.attributes.size();
    originalCount=old;
    QHash<int,int> ids;
    for (int n:replacements.keys()) {
        ids[n]=project.eventIndex(replacements.value(n));
        if (ids[n]<0) { map.attributes.resize(old); showError(t("Cannot extend terrain table")); return; }
    }
    strokeLayer=-1;
    before.clear();
    for (int i=0;i<map.grid.size();++i) if (ids.contains(map.grid[i])) {
        before.insert(i,map.grid[i]);
        map.grid[i]=ids.value(map.grid[i]);
    }
    finish();
}
