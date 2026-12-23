#include "canvas.h"
#include <QApplication>

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

static QPoint globalPoint(const QMouseEvent *event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6,0,0)
    return event->globalPosition().toPoint();
#else
    return event->globalPos();
#endif
}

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
        attributes.clear();
        actors.clear();
        items.clear();
        route.clear();
        paths.clear();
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
void Canvas::setMarks(QImage mask,QByteArray flags,int index,QVector<int> indices)
{
    markNumbers=std::move(indices);
    markIndex=index;
    marks=std::move(mask);
    attributes=std::move(flags);
    update();
}

int Canvas::actorAt(QPoint pos) const
{
    for (int index=actors.size()-1;index>=0;--index) {
        const auto &actor=actors.at(index);
        const QPoint pixel=QPoint(pos.x()/zoom,pos.y()/zoom)-actor.position+QPoint(48,64);
        if (actor.frame.valid(pixel) && qAlpha(actor.frame.pixel(pixel))) return index;
    }
    return -1;
}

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
    for (const auto &label:fishingLabels) {
        const QRect area(label.first.topLeft()*s,label.first.size()*s);
        painter.setPen(QPen(Qt::white,2));
        painter.drawRect(area.adjusted(1,1,-1,-1));
        auto box=painter.fontMetrics().boundingRect(label.second).adjusted(-4,-2,4,2);
        box.moveTopLeft(area.topLeft());
        painter.fillRect(box,QColor(10,42,62,210));
        painter.drawText(box,Qt::AlignCenter,label.second);
    }
    if (grid) {
        painter.setPen(QColor(20, 35, 38, 63));
        QRect r = e->rect();
        for (int x = r.left() / s * s; x <= r.right(); x += s)
            painter.drawLine(x, r.top(), x, r.bottom());
        for (int y = r.top() / s * s; y <= r.bottom(); y += s)
            painter.drawLine(r.left(), y, r.right(), y);
    }
    if (grouping>0) {
        painter.setPen(QPen(QColor(12,30,38,160),2));
        for (int col=0;col<width();col+=grouping*s) painter.drawLine(col,0,col,height());
        for (int row=0;row<height();row+=grouping*s) painter.drawLine(0,row,width(),row);
    }
    if (!attributes.isEmpty() && attributes.size()==marks.width()*marks.height()) {
        painter.save();
        auto glyph=font();
        glyph.setBold(true);
        const auto area=e->rect();
        for (int row=area.top()/s;row<=qMin(area.bottom()/s,marks.height()-1);++row)
            for (int col=area.left()/s;col<=qMin(area.right()/s,marks.width()-1);++col) {
                const int flags=attributes.at(row*marks.width()+col);
                if (!flags) continue;
                QString text;
                if (flags&1) text+='B';
                if (flags&2) text+='W';
                if (flags&4) text+='S';
                if (flags&8) text+='A';
                const bool numbered=!markNumbers.isEmpty();
                if (numbered) text=QString::number(markNumbers.at(row*marks.width()+col));
                glyph.setPixelSize(qBound(7,int(s/(text.size()*0.76+0.45)),18));
                painter.setFont(glyph);
                const QRect cell(col*s,row*s,s,s);
                if (s==8 && text.size()>1 && !numbered) text="+";
                if (numbered) {
                    const int width=QFontMetrics(glyph).horizontalAdvance(text);
                    glyph.setStretch(qBound(10,100*(s-1)/qMax(1,width),100));
                    painter.setFont(glyph);
                    glyph.setStretch(100);
                }
                painter.setPen(QColor(0,0,0,185));
                painter.drawText(cell.translated(1,1),Qt::AlignCenter,text);
                painter.setPen(Qt::white);
                painter.drawText(cell,Qt::AlignCenter,text);
            }
        painter.restore();
    }
    painter.save();
    for (const auto &item:items) {
        const bool blocked=fieldMode==1;
        if (fieldMode==0 && !item.sprite.isNull()) continue;
        const QRect area=blocked?item.tiles():item.area;
        QRect box(area.topLeft()*zoom,area.size()*zoom);
        QColor color=blocked?QColor("#b62235"):item.color;
        painter.setBrush(QColor(color.red(),color.green(),color.blue(),52));
        painter.setPen(QPen(color,2));
        painter.drawRect(box.adjusted(1,1,-1,-1));
        const auto text=blocked?QString("B"):item.sprite.isNull()?QString("?"):item.action;
        auto label=painter.fontMetrics().boundingRect(text).adjusted(-4,-2,4,2);
        label.moveCenter(box.center());
        label.moveBottom(box.top()>label.height()?box.top():box.bottom());
        label.moveLeft(qBound(0,label.left(),qMax(0,width()-label.width())));
        painter.fillRect(label,color);
        painter.setPen(Qt::white);
        painter.drawText(label,Qt::AlignCenter,text);
    }
    painter.restore();
    for (int i=0;i<paths.size();++i) {
        QPolygon line;
        for (auto point:paths.at(i)) line<<point*zoom;
        painter.setPen(QPen(QColor(25,17,55,170),4));
        painter.drawPolyline(line);
        QColor color=QColor::fromHsv((i*137+35)%360,160,255,215);
        painter.setPen(QPen(color,2));
        painter.drawPolyline(line);
        painter.setBrush(color);
        painter.drawEllipse(line.first(),3,3);
    }
    if (!route.isEmpty()) {
        QPolygon line;
        for (auto point:route) line<<point*zoom;
        painter.setPen(QPen(QColor("#391659"),5));
        painter.drawPolyline(line);
        painter.setPen(QPen(QColor("#ffde66"),2));
        painter.drawPolyline(line);
        painter.setBrush(QColor("#ffde66"));
        painter.setPen(QPen(QColor("#391659"),1));
        for (int index=1;index<line.size();++index) {
            QLineF segment(line.at(index-1),line.at(index));
            if (segment.length()<14) continue;
            painter.save();
            painter.translate(segment.center());
            painter.rotate(-segment.angle());
            painter.drawPolygon(QPolygon() << QPoint(6,0) << QPoint(-5,-5) << QPoint(-5,5));
            painter.restore();
        }
        painter.setBrush(QColor("#8636ad"));
        if (actors.isEmpty()) painter.drawEllipse(line.first(),7,7);
        auto label=fontMetrics().boundingRect(routeTitle).adjusted(-6,-4,6,4);
        label.moveTopLeft(line.first()+QPoint(10,10));
        if (label.right()>=width()) label.moveRight(width()-2);
        if (label.bottom()>=height()) label.moveBottom(height()-2);
        painter.fillRect(label,QColor("#391659"));
        painter.setPen(Qt::white);
        painter.drawText(label,Qt::AlignCenter,routeTitle);
    }
    for (const auto &actor:actors) {
        const QRect target((actor.position-QPoint(48,64))*zoom,actor.frame.size()*zoom);
        if (actor.focused) {
            painter.save();
            painter.setPen(QPen(QColor("#412952"),3));
            painter.setBrush(QColor("#ffe342"));
            painter.drawEllipse(actor.position*zoom,10*zoom,3*zoom);
            painter.restore();
        }
        if (target.intersects(e->rect())) painter.drawImage(target,actor.frame);
        if (!actor.badge.isEmpty()) {
            auto label=fontMetrics().boundingRect(actor.badge).adjusted(-6,-4,6,4);
            label.moveBottomLeft(actor.position*zoom+QPoint(10,-zoom*24));
            if (label.top()<0) label.moveTop(0);
            if (label.right()>=width()) label.moveRight(width()-2);
            painter.fillRect(label,QColor("#a73e08"));
            painter.setPen(Qt::white);
            painter.drawText(label,Qt::AlignCenter,actor.badge);
        }
    }
    auto outline = [&](QPoint p, QColor color) {
        if (!inBounds(p)) return;
        QRect box(p * s, (tool==Paint || tool==Pick ? stamp : QSize(1,1))*s);
        if (dragging && dragTool==Pick) box=QRect(origin*s,lastCell*s).normalized().adjusted(0,0,s-1,s-1);
        painter.setPen(QPen(QColor(15, 42, 45, 215), 3));
        painter.drawRect(box.adjusted(1, 1, -2, -2));
        painter.setPen(QPen(color, 2));
        painter.drawRect(box.adjusted(1, 1, -2, -2));
    };
    outline(selection, QColor("#ffe071"));
    if (movingRow>=0 && !fieldOffset.isNull()) for (const auto &item:items) {
        if (item.row!=movingRow) continue;
        QRect target(item.tiles().topLeft()*zoom+fieldOffset*zoom,item.area.size()*zoom);
        painter.setOpacity(0.8);
        painter.drawImage(target,item.sprite);
        painter.setPen(QPen(Qt::white,2,Qt::DashLine));
        painter.drawRect(target);
        painter.setOpacity(1);
    }
    if (hover != selection)
        outline(hover, Qt::white);
}

void Canvas::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (actorAt(event->pos())>=0) return;
    const QPoint pixel(event->pos().x()/zoom,event->pos().y()/zoom);
    if (tool==Inspect && event->button()==Qt::LeftButton)
        for (const auto &item:items) if (item.hit(pixel)) {emit fieldActivated(pixel); return;}
    if (tool==Inspect && event->button()==Qt::LeftButton) emit activated(cellAt(event->pos()));
}

void Canvas::mousePressEvent(QMouseEvent *e)
{
    if (dragging || image.isNull()) return;
    if (tool==Inspect && e->button()==Qt::LeftButton) {
        const int index=actorAt(e->pos());
        if (index>=0) {
            emit actorClicked(actors.at(index).row);
            return;
        }
        const QPoint pixel(e->pos().x()/zoom,e->pos().y()/zoom);
        for (const auto &item:items) if (item.hit(pixel)) {
            const int row=item.row;
            const bool single=std::count_if(items.cbegin(),items.cend(),[pixel](const auto &m){return m.hit(pixel);})==1;
            emit fieldClicked(pixel);
            if (single) { movingRow=row; fieldPress=e->pos(); fieldOffset={}; }
            return;
        }
    }
    dragTool = e->button() == Qt::MiddleButton ? Pan :
        e->button() == Qt::RightButton ? Pick : tool;
    dragging = true;
    lastGlobal = globalPoint(e);
    lastCell = cellAt(e->pos());
    if (dragTool == Pan) { setCursor(Qt::ClosedHandCursor); return; }
    origin=lastCell;
    if (dragTool==Pick) { select(origin); return; }
    emit startEdit();
    if (inBounds(lastCell)) emit applyTool(lastCell, dragTool);
}

void Canvas::mouseMoveEvent(QMouseEvent *e)
{
    if (movingRow>=0) {
        if (e->buttons() & Qt::LeftButton) {
            fieldOffset=(cellAt(e->pos())-cellAt(fieldPress))*8;
            update();
            return;
        }
        movingRow=-1;
    }
    const int actor=actorAt(e->pos());
    QStringList hints;
    if (actor>=0) hints<<actors.at(actor).name;
    for (const auto &item:items)
        if (item.hit({e->pos().x()/zoom,e->pos().y()/zoom})) hints<<item.title;
    setToolTip(hints.join("\n"));
    if (dragging && dragTool == Pan) {
        QPoint current = globalPoint(e);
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
    if (dragTool==Pick) {
        if (inBounds(pos)) lastCell=pos;
        update();
        return;
    }
    if (inBounds(pos)) {
        if (dragTool==Paint && stamp!=QSize(1,1)) {
            const auto delta=pos-origin;
            const auto target=origin+QPoint(delta.x()/stamp.width()*stamp.width(),delta.y()/stamp.height()*stamp.height());
            if (target!=lastCell) emit applyTool(target,dragTool);
            lastCell=target;
            return;
        }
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
    if (dragTool==Pick) {
        if (inBounds(origin) && inBounds(lastCell))
            emit picked(QRect(QPoint(qMin(origin.x(),lastCell.x()),qMin(origin.y(),lastCell.y())),
                              QPoint(qMax(origin.x(),lastCell.x()),qMax(origin.y(),lastCell.y()))));
    } else if (dragTool != Pan) emit finishEdit();
}

void Canvas::mouseReleaseEvent(QMouseEvent *e)
{
    if (movingRow>=0 && e->button()==Qt::LeftButton) {
        const int row=movingRow;
        movingRow=-1;
        const QPoint delta=(cellAt(e->pos())-cellAt(fieldPress))*8;
        if (!delta.isNull() && rect().contains(e->pos()) &&
            (e->pos()-fieldPress).manhattanLength()>=QApplication::startDragDistance())
            emit fieldMoved(row,delta);
        update();
        return;
    }
    if (dragging && tool==Inspect && e->button()==Qt::RightButton && origin==lastCell && origin==cellAt(e->pos())) {
        dragging=false;
        emit fieldContext({e->pos().x()/zoom,e->pos().y()/zoom});
        return;
    }
    endStroke();
}
bool Canvas::event(QEvent *e)
{
    if (e->type() == QEvent::UngrabMouse || e->type() == QEvent::WindowDeactivate) {
        movingRow=-1;
        endStroke();
    }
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
