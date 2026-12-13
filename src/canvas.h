#pragma once

#include <QImage>
#include <QWidget>

class Canvas final : public QWidget
{
    Q_OBJECT
public:
    enum Tool { Inspect, Paint, Pick, Erase, Fill, Pan };
    explicit Canvas(QWidget *parent = nullptr);
    void setImage(const QImage &image, bool newMap = false);
    int scale() const { return zoom; }
    int pitch() const { return 8 * zoom; }
    void setScale(int value);
    void setTool(Tool value);
    void select(QPoint pos);
    QPoint selected() const { return selection; }
    void setGrid(bool on);
    void setMarks(QImage mask);
    bool inBounds(QPoint cell) const;

signals:
    void startEdit();
    void applyTool(QPoint cell, Canvas::Tool tool);
    void finishEdit();
    void hovered(QPoint cell);
    void requestZoom(int delta, QPoint anchor);
    void requestPan(QPoint delta);

protected:
    void paintEvent(QPaintEvent *) override;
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
    int zoom = 2;
    Tool tool = Inspect, dragTool = Inspect;
    bool grid = false, dragging = false;
    QPoint selection{-1, -1}, hover{-1, -1}, lastCell, lastGlobal;
};
