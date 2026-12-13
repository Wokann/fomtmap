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
