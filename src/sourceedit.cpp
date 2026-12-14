#include "sourceedit.h"
#include <QPainter>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollBar>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QWheelEvent>
#include <stdexcept>

namespace {
class ScriptHighlighter final : public QSyntaxHighlighter
{
public:
    explicit ScriptHighlighter(QTextDocument *doc) : QSyntaxHighlighter(doc) {}
private:
    void highlightBlock(const QString &line) override
    {
        static const QRegularExpression token(
            R"re((//.*)|("(?:\\.|[^"\\])*")|(#\w+|\b(?:if|else|while|void|return|const|char|switch|case|break|continue|default|goto|NEG|script_table|mary_text_table)\b)|(\b(?:EventScript_|gText_)\w+)|(\b[A-Z_][A-Z_0-9]+\b))re");
        for (auto it=token.globalMatch(line);it.hasNext();) {
            const auto m=it.next();
            const QColor color(m.capturedStart(1)>=0?"#697e78":m.capturedStart(2)>=0?"#99531b":
                m.capturedStart(3)>=0?"#6249ab":m.capturedStart(4)>=0?"#1565a0":"#087664");
            setFormat(int(m.capturedStart()),int(m.capturedLength()),color);
        }
    }
};
[[noreturn]] void error(QString text) { throw std::runtime_error(text.toUtf8().constData()); }
QByteArray contents(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) error(file.errorString());
    const auto bytes=file.readAll();
    if (file.error()!=QFile::NoError) error(file.errorString());
    return bytes;
}
}

SourceEdit::SourceEdit(QWidget *parent) : QPlainTextEdit(parent)
{
    gutter=new QWidget(this);
    gutter->setObjectName("lineNumbers");
    gutter->installEventFilter(this);
    connect(this,&QPlainTextEdit::blockCountChanged,this,&SourceEdit::layoutGutter);
    connect(this,&QPlainTextEdit::updateRequest,this,[this]{gutter->update();});
    connect(this,&QPlainTextEdit::cursorPositionChanged,this,[this]{gutter->update();});
    layoutGutter();
    new ScriptHighlighter(document());
    setLineWrapMode(WidgetWidth);
    setReadOnly(true);
}

void SourceEdit::layoutGutter()
{
    const int width=12+fontMetrics().horizontalAdvance('9')*qMax(2,int(QString::number(blockCount()).size()));
    if (viewportMargins().left()!=width) setViewportMargins(width,0,0,0);
    const auto area=viewport()->geometry();
    gutter->setGeometry(area.left()-width,area.top(),width,area.height());
    gutter->update();
}

void SourceEdit::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    layoutGutter();
}

bool SourceEdit::eventFilter(QObject *object,QEvent *event)
{
    if (object!=gutter || event->type()!=QEvent::Paint)
        return QPlainTextEdit::eventFilter(object,event);
    QPainter painter(gutter);
    painter.fillRect(gutter->rect(),QColor("#eff4f2"));
    painter.setFont(font());
    for (auto block=firstVisibleBlock();block.isValid();block=block.next()) {
        const int top=qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
        if (top>=gutter->height()) break;
        const bool current=block.blockNumber()==textCursor().blockNumber();
        painter.setPen(QColor(current?"#006650":"#637973"));
        painter.drawText(0,top,gutter->width()-6,fontMetrics().height(),Qt::AlignRight|Qt::AlignVCenter,
                         QString::number(block.blockNumber()+1));
    }
    return true;
}

void SourceEdit::openFile(const QString &fileName,const QString &placeholder)
{
    path.clear();
    setExtraSelections({});
    setReadOnly(true);
    setPlainText(placeholder);
    if (fileName.isEmpty()) return;
    original=contents(fileName);
    bom=original.startsWith("\xEF\xBB\xBF");
    auto raw=bom?original.mid(3):original;
    crlf=raw.contains("\r\n");
    if (crlf) {
        QByteArray check=raw;
        check.replace("\r\n","");
        if (check.contains('\n')) error("Mixed line endings: "+fileName);
        raw.replace("\r\n","\n");
    }
    auto text=QString::fromUtf8(raw);
    if (raw.contains('\r') || raw.contains('\0') || text.toUtf8()!=raw)
        error("Expected a UTF-8 source file: "+fileName);
    setPlainText(text);
    if (toPlainText()!=text) error("Non-roundtripping text: "+fileName);
    path=fileName;
    setReadOnly(false);
    document()->setModified(false);
}

void SourceEdit::save()
{
    if (!modified()) return;
    if (path.isEmpty() || QFileInfo(path).canonicalFilePath()!=path || contents(path)!=original)
        error("Source changed on disk: "+path);
    auto bytes=toPlainText().toUtf8();
    if (crlf) bytes.replace("\n","\r\n");
    if (bom) bytes.prepend("\xEF\xBB\xBF");
    if (bytes!=original) {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit())
            error(file.errorString());
        if (contents(path)!=bytes) error("Read-back mismatch: "+path);
        original=bytes;
    }
    document()->setModified(false);
}

void SourceEdit::scaleBy(int delta)
{
    const int target=delta==0?0:qBound(-4,zoom+delta,32);
    zoomIn(target-zoom);
    zoom=target;
    layoutGutter();
}

void SourceEdit::goToLine(int line)
{
    auto block=document()->findBlockByNumber(qBound(0,line-1,document()->blockCount()-1));
    setTextCursor(QTextCursor(block));
    centerCursor();
}

bool SourceEdit::search(const QString &term,bool backwards)
{
    if (term.isEmpty()) return false;
    const auto flags=backwards?QTextDocument::FindBackward:QTextDocument::FindFlags{};
    const auto start=textCursor();
    if (find(term,flags)) return true;
    moveCursor(backwards?QTextCursor::End:QTextCursor::Start);
    if (find(term,flags)) return true;
    setTextCursor(start);
    return false;
}

namespace {
struct TextEntry {
    QString name;
    int begin, end;
    QList<int> pages;
};

// Identify source declarations instead of comparing translated string contents.
// A page marker only counts inside a quoted literal, never inside a comment.
QList<TextEntry> entries(const QString &body)
{
    static const QRegularExpression token(
        R"re(//[^\n]*|/\*[\s\S]*?\*/|("(?:\\.|[^"\\])*")|\b(?:const\s+)?char\s+(\w+)\s*\[\s*\]\s*=|;)re");
    QList<TextEntry> result;
    bool active=false;
    for (auto it=token.globalMatch(body);it.hasNext();) {
        const auto m=it.next();
        if (m.capturedStart(2)>=0) {
            const int start=int(m.capturedStart());
            result.append({m.captured(2),start,int(body.size()),{start}});
            active=true;
        } else if (active && m.capturedStart(1)>=0) {
            for (int p=int(m.capturedStart())+1;p+1<m.capturedEnd();++p) {
                if (body[p]!='\\') continue;
                if (body[++p]=='p') result.last().pages.append(p+1);
            }
        } else if (active && m.capturedView()==u";") {
            result.last().end=int(m.capturedEnd());
            active=false;
        }
    }
    return result;
}
}

SourceEdit::Position SourceEdit::position(bool regional) const
{
    Position p;
    p.cursor=textCursor().position();
    p.anchor=textCursor().anchor();
    p.scrollX=horizontalScrollBar()->value();
    p.scrollY=verticalScrollBar()->value();
    if (!regional) return p;
    for (const auto &entry:entries(toPlainText())) {
        if (entry.begin>p.cursor) break;
        p.variable=entry.name;
        p.page=0;
        while (p.page+1<entry.pages.size() && entry.pages[p.page+1]<=p.cursor) ++p.page;
        const auto first=document()->findBlock(entry.pages.at(p.page));
        p.row=textCursor().blockNumber()-first.blockNumber();
        p.column=textCursor().positionInBlock();
    }
    return p;
}

SourceEdit::RestoreResult SourceEdit::restore(const Position &p)
{
    if (path.isEmpty()) return MissingFile;
    if (p.variable.isEmpty()) {
        auto cursor=textCursor();
        const int end=document()->characterCount()-1;
        cursor.setPosition(qMin(p.anchor,end));
        cursor.setPosition(qMin(p.cursor,end),QTextCursor::KeepAnchor);
        setTextCursor(cursor);
        horizontalScrollBar()->setValue(p.scrollX);
        verticalScrollBar()->setValue(p.scrollY);
        return Exact;
    }
    for (const auto &entry:entries(toPlainText())) {
        if (entry.name!=p.variable) continue;
        const int page=qMin(p.page,int(entry.pages.size())-1);
        const int start=entry.pages.at(page);
        const int end=entry.pages.value(page+1,entry.end)-1;
        const auto first=document()->findBlock(start);
        const auto last=document()->findBlock(end);
        auto block=document()->findBlockByNumber(qMin(first.blockNumber()+p.row,last.blockNumber()));
        auto cursor=textCursor();
        cursor.setPosition(qBound(start,block.position()+qMin(block.length()-1,p.column),end));
        setTextCursor(cursor);
        centerCursor();
        return page==p.page?Exact:MissingPage;
    }
    return MissingVariable;
}

void SourceEdit::wheelEvent(QWheelEvent *e)
{
    if (e->modifiers().testFlag(Qt::ControlModifier) && e->angleDelta().y()) {
        scaleBy(e->angleDelta().y()>0?1:-1);
        e->accept();
    } else QPlainTextEdit::wheelEvent(e);
}

void SourceEdit::keyPressEvent(QKeyEvent *e)
{
    if (e->matches(QKeySequence::Find)) { emit findRequested(); return; }
    if (e->key()==Qt::Key_F3) { emit nextRequested(e->modifiers().testFlag(Qt::ShiftModifier)); return; }
    if (e->modifiers().testFlag(Qt::ControlModifier)) {
        switch (e->key()) {
        case Qt::Key_Plus: case Qt::Key_Equal: scaleBy(1); return;
        case Qt::Key_Minus: scaleBy(-1); return;
        case Qt::Key_0: scaleBy(0); return;
        case Qt::Key_G: emit lineRequested(); return;
        default: break;
        }
    }
    QPlainTextEdit::keyPressEvent(e);
}

void SourceEdit::mouseDoubleClickEvent(QMouseEvent *event)
{
    QPlainTextEdit::mouseDoubleClickEvent(event);
    if (event->button()==Qt::LeftButton) followAt(event->pos());
}

QString SourceEdit::mapAtReference(const QString &source,int position)
{
    // Track lexical scopes in the live script. An inner item switch must not
    // erase the enclosing map case. Consecutive cases share an ambiguous body.
    static const QRegularExpression ignored(R"re(//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*")re");
    auto body=source.left(position);
    body.replace(ignored," ");
    static const QRegularExpression token(
        R"(\bcase\s+(\w+)\s*:|\bdefault\s*:|\bif\s*\(\s*(?:GetEntityMapId\s*\(\s*\w+\s*\)|GetPreservedPlayerMapId\s*\(\s*\))\s*==\s*(MAP_\w+)\s*\)\s*\{|\bChangeMap\s*\(\s*(MAP_\w+)\s*,|[{};])");
    struct Scope { QString inherited,active; bool pending=false; };
    QList<Scope> stack{Scope{}};
    for (auto i=token.globalMatch(body);i.hasNext();) {
        const auto m=i.next();
        auto &scope=stack.last();
        if (m.capturedStart(1)>=0 || m.captured().startsWith("default")) {
            const auto key=m.captured(1);
            scope.active=scope.pending?QString():key.startsWith("MAP_")?key:scope.inherited;
            scope.pending=true;
        } else if (m.captured()=="}") {
            if (stack.size()==1) return {};
            stack.removeLast();
        } else {
            scope.pending=false;
            if (m.capturedStart(3)>=0) scope.active=m.captured(3);
            else if (m.captured().endsWith('{')) {
                const auto map=m.capturedStart(2)>=0?m.captured(2):scope.active;
                stack.append(Scope{map,map});
            }
        }
    }
    return stack.last().active;
}

void SourceEdit::followAt(QPoint point)
{
    auto cursor=cursorForPosition(point);
    if (textTable) {
        for (const auto &entry:entries(toPlainText())) {
            if (cursor.position()>=entry.begin && cursor.position()<entry.end) {
                emit followText(entry.name);
                break;
            }
        }
        return;
    }
    cursor.select(QTextCursor::WordUnderCursor);
    emit follow(cursor.selectedText());
}

void SourceEdit::mousePressEvent(QMouseEvent *e)
{
    if (e->button()==Qt::LeftButton && e->modifiers().testFlag(Qt::ControlModifier)) {
        followAt(e->pos());
        return;
    }
    QPlainTextEdit::mousePressEvent(e);
}
