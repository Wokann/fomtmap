#pragma once

#include <QPlainTextEdit>

class SourceEdit : public QPlainTextEdit
{
    Q_OBJECT
public:
    explicit SourceEdit(QWidget *parent=nullptr);
    void openFile(const QString &path,const QString &placeholder);
    bool modified() const { return !isReadOnly() && document()->isModified(); }
    void save();
    void setTextTable(bool on) { textTable=on; }
    int zoomLevel() const { return zoom; }
    void scaleBy(int delta);
    void goToLine(int line);
    struct Position {
        QString variable;
        int page=0, row=0, column=0, cursor=0, anchor=0, scrollX=0, scrollY=0;
    };
    enum RestoreResult { Exact, MissingFile, MissingVariable, MissingPage };
    Position position(bool regional) const;
    RestoreResult restore(const Position &position);
    bool search(const QString &term,bool backwards=false);
    static QString mapAtReference(const QString &source,int position);
signals:
    void follow(QString symbol);
    void followText(QString symbol);
    void findRequested();
    void lineRequested();
    void nextRequested(bool backwards);
protected:
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
private:
    QWidget *gutter=nullptr;
    void layoutGutter();
    void followAt(QPoint point);
    QString path;
    QByteArray original;
    bool bom=false, crlf=false;
    bool textTable=false;
    int zoom=0;
};
