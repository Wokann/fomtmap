#pragma once

#include <QImage>
#include <QPolygon>
#include <QWidget>

class Canvas final : public QWidget
{
    Q_OBJECT
public:
    enum Tool { Inspect, Paint, Pick, Erase, Fill, Pan };
    struct FieldMarker {
        QRect area;
        QString title, action, script;
        QColor color;
        int row;
        QImage sprite;
        QRect tiles() const { return {{area.x()/8*8,area.y()/8*8},area.size()}; }
        bool hit(QPoint p) const { return area.contains(p) || tiles().contains(p); }
    };
    void setFieldMode(int mode) { fieldMode=mode; update(); }
    void setFieldMarkers(QList<FieldMarker> markers) { items=std::move(markers); update(); }
    const QList<FieldMarker> &fieldMarkers() const { return items; }
    struct Actor { int row; QPoint position; QImage frame; QString name; QString badge={}; bool focused=false; };
    void setActors(QList<Actor> list) { actors=std::move(list); update(); }
    const QList<Actor> &visibleActors() const { return actors; }
    explicit Canvas(QWidget *parent = nullptr);
    void setImage(const QImage &image, bool newMap = false);
    int scale() const { return zoom; }
    int pitch() const { return 8 * zoom; }
    void setScale(int value);
    void setTool(Tool value);
    void select(QPoint pos);
    QPoint selected() const { return selection; }
    void setPaths(QList<QPolygon> lines) { paths=std::move(lines); update(); }
    int pathCount() const { return paths.size()+int(!route.isEmpty()); }
    void setRoute(QPolygon path,QString title={}) { route=path; routeTitle=title; update(); }
    void setGrouping(int size) { grouping=size; update(); }
    void setStamp(QSize size) { stamp=size; update(); }
    void setGrid(bool on);
    void setMarks(QImage mask,QByteArray flags={},int index=-1,QVector<int> indices={});
    int isolatedIndex() const { return markIndex; }
    QList<QPair<QRect,QString>> fishingLabels;
    bool inBounds(QPoint cell) const;

signals:
    void fieldClicked(QPoint pixel);
    void fieldActivated(QPoint pixel);
    void fieldContext(QPoint pixel);
    void fieldMoved(int row,QPoint delta);
    void actorClicked(int row);
    void picked(QRect area);
    void activated(QPoint cell);
    void startEdit();
    void applyTool(QPoint cell, Canvas::Tool tool);
    void finishEdit();
    void hovered(QPoint cell);
    void requestZoom(int delta, QPoint anchor);
    void requestPan(QPoint delta);

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    bool event(QEvent *) override;

private:
    QPoint cellAt(QPoint p) const;
    void endStroke();
    QImage image, marks;
    QByteArray attributes;
    int markIndex=-1;
    QVector<int> markNumbers;
    int fieldMode=0;
    QList<FieldMarker> items;
    int movingRow=-1;
    QPoint fieldPress,fieldOffset;
    QList<Actor> actors;
    int actorAt(QPoint pos) const;
    int zoom = 2;
    Tool tool = Inspect, dragTool = Inspect;
    bool grid = false, dragging = false;
    QList<QPolygon> paths;
    QPolygon route;
    QString routeTitle;
    int grouping=0;
    QSize stamp{1,1};
    QPoint origin;
    QPoint selection{-1, -1}, hover{-1, -1}, lastCell, lastGlobal;
};
