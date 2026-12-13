#include "canvas.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

Canvas::Canvas(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    setTool(Inspect);
}

void Canvas::setImage(const QImage &next, bool newMap)
{
    image = next;
    if (newMap) {
        selection = hover = {-1, -1};
        marks = {};
    }
    setFixedSize(image.size() * zoom);
    update();
}

void Canvas::setScale(int value)
{
    zoom = qBound(1, value, 8);
    setFixedSize(image.size() * zoom);
    update();
}

void Canvas::setTool(Tool value)
{
    tool = value;
    setCursor(tool == Pan ? Qt::OpenHandCursor : Qt::CrossCursor);
}

void Canvas::select(QPoint pos) { selection = pos; update(); }
void Canvas::setGrid(bool on) { grid = on; update(); }
void Canvas::setMarks(QImage mask) { marks = std::move(mask); update(); }

bool Canvas::inBounds(QPoint p) const
{
    return p.x() >= 0 && p.y() >= 0 && p.x() < width() / pitch() && p.y() < height() / pitch();
}

QPoint Canvas::cellAt(QPoint p) const
{
    return rect().contains(p) ? QPoint(p.x() / pitch(), p.y() / pitch()) : QPoint(-1, -1);
}

void Canvas::paintEvent(QPaintEvent *e)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.fillRect(rect(), QColor("#d4ddd8"));
    painter.drawImage(rect(), image);
    if (!marks.isNull())
        painter.drawImage(rect(), marks);
    const int s = pitch();
    if (grid) {
        painter.setPen(QColor(20, 35, 38, 63));
        QRect r = e->rect();
        for (int x = r.left() / s * s; x <= r.right(); x += s)
            painter.drawLine(x, r.top(), x, r.bottom());
        for (int y = r.top() / s * s; y <= r.bottom(); y += s)
            painter.drawLine(r.left(), y, r.right(), y);
    }
    auto outline = [&](QPoint p, QColor color) {
        if (!inBounds(p)) return;
        QRect box(p * s, QSize(s, s));
        painter.setPen(QPen(QColor(15, 42, 45, 215), 3));
        painter.drawRect(box.adjusted(1, 1, -2, -2));
        painter.setPen(QPen(color, 2));
        painter.drawRect(box.adjusted(1, 1, -2, -2));
    };
    outline(selection, QColor("#ffe071"));
    if (hover != selection)
        outline(hover, Qt::white);
}

void Canvas::mousePressEvent(QMouseEvent *e)
{
    if (dragging || image.isNull()) return;
    dragTool = e->button() == Qt::MiddleButton ? Pan :
        e->button() == Qt::RightButton ? Pick : tool;
    dragging = true;
    lastGlobal = e->globalPosition().toPoint();
    lastCell = cellAt(e->pos());
    if (dragTool == Pan) { setCursor(Qt::ClosedHandCursor); return; }
    emit startEdit();
    if (inBounds(lastCell)) emit applyTool(lastCell, dragTool);
}

void Canvas::mouseMoveEvent(QMouseEvent *e)
{
    if (dragging && dragTool == Pan) {
        QPoint current = e->globalPosition().toPoint();
        emit requestPan(lastGlobal - current);
        lastGlobal = current;
        return;
    }
    QPoint pos = cellAt(e->pos());
    if (hover != pos) {
        hover = pos;
        emit hovered(pos);
        update();
    }
    if (!dragging || pos == lastCell || dragTool == Fill) return;
    if (inBounds(pos)) {
        const QPoint delta = pos - lastCell;
        const int steps = inBounds(lastCell) && (dragTool == Paint || dragTool == Erase)
            ? qMax(qAbs(delta.x()), qAbs(delta.y())) : 1;
        for (int i = 1; i <= steps; ++i)
            emit applyTool(lastCell + delta * (double(i) / steps), dragTool);
    }
    lastCell = pos;
}

void Canvas::endStroke()
{
    if (!dragging) return;
    dragging = false;
    setTool(tool);
    if (dragTool != Pan) emit finishEdit();
}

void Canvas::mouseReleaseEvent(QMouseEvent *) { endStroke(); }
bool Canvas::event(QEvent *e)
{
    if (e->type() == QEvent::UngrabMouse || e->type() == QEvent::WindowDeactivate)
        endStroke();
    return QWidget::event(e);
}

void Canvas::leaveEvent(QEvent *)
{
    hover = {-1, -1};
    emit hovered(hover);
    update();
}

void Canvas::wheelEvent(QWheelEvent *e)
{
    if (e->modifiers().testFlag(Qt::ControlModifier) && e->angleDelta().y()) {
        emit requestZoom(e->angleDelta().y() > 0 ? 1 : -1, e->position().toPoint());
        e->accept();
    } else e->ignore();
}
