#pragma once

#include "canvas.h"
#include "fieldtable.h"
#include "scheduledate.h"
#include "gamenames.h"
#include "actors.h"
#include "language.h"
#include "project.h"
#include "scenes.h"
#include "sourceedit.h"
#include <QMainWindow>
#include <QUndoStack>
#include <functional>

class RoutePlayer;
class QTimeEdit;
class QLabel;
class QComboBox;
class QLineEdit;
class QPushButton;
class QCheckBox;
class QTreeWidget;
class QTreeWidgetItem;
class QScrollArea;
class QStringListModel;
class QTabWidget;
class QTabBar;
class QPlainTextEdit;
class QSplitter;
class QStackedWidget;
class QSpinBox;
class QButtonGroup;

class Editor final : public QMainWindow
{
    Q_OBJECT
public:
    explicit Editor(const QString &language = {}, QWidget *parent = nullptr);
    ~Editor() override;
    bool openProject(const QString &path, const QString &region = "jp", const QString &map = {},
                     const QString &localization = {});
protected:
    void closeEvent(QCloseEvent *event) override;
private:
    Project project;
    Language t;
    QList<std::function<void()>> translations;
    QMainWindow *workspace = nullptr;
    QStackedWidget *workViews;
    QStackedWidget *mapViews,*bottomViews;
    QTabBar *bottomTabs;
    void clearTimeline();
    void mapTools(QMenu *menu);
    void editMini(bool farm);
    void editRelocation(QString file);
    void editAnimation(QString file);
    QSplitter *scriptView;
    QWidget *scriptHeader, *catalogPanel;
    QPushButton *expandScript;
    void setScriptExpanded(bool expanded);
    QDockWidget *catalogDock, *tilesDock, *eventsDock, *scriptDock;
    QToolBar *drawBar, *overlayBar, *displayBar;
    QWidget *calendarRow, *playbackRow;
    QByteArray focusLayout;
    bool layoutLoaded=false, autoScript=false;
    void buildWorkspace();
    void loadLayout();
    void resetLayout();
    void toggleFocus();
    void revealScript();
    void suspendFloats(bool suspend);
    QTabWidget *pages;
    QWidget *routePage;
    bool closeRoute(bool force=false);
    QLabel *mapTitle, *sizeInfo, *status, *changed, *selected, *eventInfo, *assetInfo, *brushInfo;
    QComboBox *regionBox, *localizationBox, *languageBox, *palette, *terrain, *scripts, *bank;
    QLineEdit *search;
    QTreeWidget *maps, *events;
    QScrollArea *view, *sheet;
    Canvas *canvas, *atlas;
    QComboBox *tileMode;
    QTreeWidget *allEvents;
    QPushButton *setEvent;
    QWidget *terrainKeys;
    QCheckBox *isolateTerrain;
    QCheckBox *showIndices;
    QComboBox *terrainAction,*terrainScript;
    int originalCount=-1;
    QPushButton *addAttribute,*deleteAttribute;
    void changeAttributes(const Layout &next,int index);
    void refreshAttributeSelection();
    QWidget *makeAttributeRow(int index,Terrain value,bool editable,int count,QStringListModel *model);
    QSize stampSize{1,1};
    QVector<int> stamp, componentCells;
    QImage componentSheet(int size);
    void removeScene();
    int stampLayer=-2;
    void pickArea(QRect area,bool fromMap);
    void configureEvent();
    bool prepareRegistration();
    QString createEvent();
    void removeEvent();
    void unbindEvent(bool global);
    void manageLayout(bool remove);
    void manageLocation();
    void extendLayout();
    void restoreExtension(bool redo);
    QSize smallerLayout,largerLayout;
    void followSymbol(const QString &symbol);
    void openEvent(QString symbol);
    void updateEventLinks(const QString &symbol);
    void addScene();
    void loadScenes();
    QLabel *sourceTitle;
    void activateSource(SourceEdit *editor);
    QWidget *sourcePanel;
    SourceEdit *source, *mary, *regional;
    QTreeWidget *routes, *fieldList;
    QCheckBox *showItems;
    QPushButton *itemScript;
    std::function<void()> refreshCalendar;
    FieldIcons fieldIcons;
    Project seasonView;
    int fieldSeason() const;
    void prepareSeason();
    void openFieldScript();
    void syncFieldEvents();
    QLabel *fieldInfo;
    QPushButton *takeItem;
    QWidget *fieldPanel();
    void loadFieldItems();
    void updateFieldItems();
    FieldTable fields,originalFields;
    void rebuildFields();
    void connectFieldTools();
    void fieldMenu(QPoint pixel);
    void manageFields(QString slot={},QPoint target={-1,-1});
    void applyFields(const FieldTable &next);
    void addField(QPoint pos,QString existing={},int group=-1,QString current={});
    void changeField(QString slot,QString kind,int season,QPoint pos);
    void updateFieldSelection();
    Actors actors;
    GameNames gameNames;
    void updateGameNames();
    QCheckBox *showNpcs, *showRoutes;
    QComboBox *npcReferences;
    QString npcMap;
    ScheduleDate date;
    QHash<QString,QStringList> scheduleTables;
    QWidget *calendarControls();
    void renderOverview();
    RoutePlayer *mainPlayer;
    QTimeEdit *groupStart;
    QComboBox *groupSpan;
    QPushButton *allNpcs;
    QPushButton *allSchedules, *todaySchedules;
    void resetNpcFilters();
    bool filterNpcDate() const;
    QWidget *groupRange;
    qint64 groupFrame=-1;
    void prepareMainPlayer();
    void prepareGroupPlayer();
    void returnToGroup();
    void focusGroup();
    void markGroup(const QSet<int> &rows);
    QSet<int> activeRows;
    void updateNpcs();
    void showNpc(int row);
    void updateNpcReferences();
    void locateNpcReference(int index);
    void loadRoutes();
    void editRoute();
    void openRouteItem(QTreeWidgetItem *item);
    void editSchedule();
    void editScheduleFor(QString name,int schedule,int index,int preferredPath=-1);
    QWidget *scheduleBrowser();
    void timeline();
    SourceEdit::Position pendingPosition;
    int pendingCursor=-1;
    QString missingEvent;
    QString eventKey() const;
    bool switchRegion(const QString &region,const QString &localization);
    bool leaveSource();
    void editActions();
    QCheckBox *visible[3], *flipX, *flipY;
    QButtonGroup *tools, *overlay, *itemOverlay, *layer;
    int preferredLayer=0, preferredTool=Canvas::Inspect;
    bool preferredVisibility[3]={true,true,true};
    void restoreTool();
    QPushButton *saveButton, *backButton, *jumpBack, *sourceBack, *external, *zoomText, *undoButton, *redoButton;
    void updateBackActions();
    QStringList viewedScripts;
    QString localKey() const;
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
    struct Place { QString map; QPoint cell; QPoint offset; QString script; int page; int cursor; int scale; bool fromScript; };
    QList<Place> history;

    void bind(QObject *object, const QString &key, const char *property = "text");
    void choices(QComboBox *, const QStringList &);
    QPushButton *button(const QString &key, const QString &name = {});
    QLabel *label(const QString &key);
    void setupMenus();
    void syncMenus();
    void setupPreferences();
    void recordProject();
    QWidget *toolbar();
    QWidget *browser();
    QWidget *middle();
    QWidget *inspector();
    QWidget *sourcePane();
    void translate();
    void chooseProject();
    void rescan();
    QPushButton *issues;
    void refresh(bool newProject,bool keepScript=false);
    bool navigate(const QString &name, bool remember = true,bool keepScript=false);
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
    bool canLeave(bool keepScript=false);
    bool save(bool keepScript=false);
};
