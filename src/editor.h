#pragma once

#include "canvas.h"
#include "language.h"
#include "project.h"
#include "scenes.h"
#include "sourceedit.h"
#include <QMainWindow>
#include <QUndoStack>
#include <functional>

class QLabel;
class QComboBox;
class QLineEdit;
class QPushButton;
class QCheckBox;
class QTreeWidget;
class QScrollArea;
class QTabWidget;
class QTabBar;
class QPlainTextEdit;
class QSplitter;
class QSpinBox;
class QButtonGroup;

class Editor final : public QMainWindow
{
    Q_OBJECT
public:
    explicit Editor(const QString &language = {}, QWidget *parent = nullptr);
    bool openProject(const QString &path, const QString &region = "jp", const QString &map = {});
protected:
    void closeEvent(QCloseEvent *event) override;
private:
    Project project;
    Language t;
    QList<std::function<void()>> translations;
    QWidget *workspace = nullptr;
    QLabel *mapTitle, *sizeInfo, *status, *changed, *selected, *eventInfo, *assetInfo, *brushInfo;
    QComboBox *regionBox, *languageBox, *palette, *terrain, *scripts, *bank;
    QLineEdit *search;
    QTreeWidget *maps, *events;
    QScrollArea *view, *sheet;
    Canvas *canvas, *atlas;
    QTabWidget *tabs;
    QTabBar *sourceTabs;
    QSplitter *center;
    QWidget *sourcePanel;
    SourceEdit *source;
    int loadedTab=0;
    SourceEdit::Position pendingPosition;
    int pendingCursor=-1;
    QString missingEvent;
    QString eventKey() const;
    bool switchRegion(const QString &region);
    bool leaveSource();
    void editActions();
    QCheckBox *visible[3], *flipX, *flipY;
    QButtonGroup *tools, *overlay, *layer;
    QPushButton *saveButton, *backButton, *sourceBack, *external, *zoomText, *undoButton, *redoButton;
    QStringList viewedScripts;
    QString sourcePath;
    QUndoStack edits;
    Layout baseline;
    Scenes scenes;
    Project preview;
    bool previewing=false;
    QTreeWidget *sceneList;
    QHash<QString,QStringList> choicesByMap;
    void rememberScenes();
    QLabel *sceneInfo;
    QPushButton *baseButton;
    const Layout &displayed() const { return previewing ? preview.map : project.map; }
    void listScenes();
    void previewScenes();
    void describeScene();
    int brush = 0, strokeLayer = 0;
    QHash<int, int> before;
    bool painting = false, renderQueued = false;
    struct Place { QString map; QPoint cell; QPoint offset; };
    QList<Place> history;

    void bind(QObject *object, const QString &key, const char *property = "text");
    void choices(QComboBox *, const QStringList &);
    QPushButton *button(const QString &key, const QString &name = {});
    QLabel *label(const QString &key);
    QWidget *toolbar();
    QWidget *browser();
    QWidget *middle();
    QWidget *inspector();
    QWidget *sourcePane();
    void translate();
    void chooseProject();
    void rescan();
    QPushButton *issues;
    void refresh(bool newProject);
    bool navigate(const QString &name, bool remember = true);
    void back();
    void updateMaps();
    void selectMap();
    void updateEvents();
    void updateInfo(QPoint cell);
    void updateBrush();
    void updateLayer();
    void updateMarks();
    void updateDirty();
    void showError(const QString &text);
    void displayScript(const QString &symbol, bool remember = true);
    void readSource();
    void inspect(QPoint pos, bool reveal = false);
    void centerAt(QPoint pos);
    void zoom(int scale, QPoint anchor = {-1,-1});
    void render();
    void queueRender();
    int active() const;
    int value(int channel, int index) const;
    void assign(int channel, int index, int data);
    void apply(QPoint pos, Canvas::Tool tool);
    void finish();
    bool dirty(int channel) const;
    bool canLeave();
    bool save();
};
