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
signals:
    void follow(QString symbol);
    void findRequested();
    void lineRequested();
    void nextRequested(bool backwards);
protected:
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
private:
    QString path;
    QByteArray original;
    bool bom=false, crlf=false;
    int zoom=0;
};
