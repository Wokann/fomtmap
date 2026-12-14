#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <functional>

class Language;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;

class RoutePlayer final : public QWidget {
    Q_OBJECT
public:
    RoutePlayer(const Language &language,const QString &playName);
    void translate();
    void setDuration(qint64 frames);
    void pause();
    bool playing() const { return timer.isActive(); }
    void playNow();
    void seekTo(qint64 frame);
    bool hasPosition() const { return active; }
    qint64 frame() const { return qint64(position); }
    void setGameStart(int minute) { startMinute=minute; display(); }
    void stop();
    double speed() const { return factor; }
    std::function<void(qint64)> draw;
    std::function<void()> reset;
private:
    const Language &t;
    QPushButton *play,*halt,*slower,*faster;
    QCheckBox *loop;
    QComboBox *rate;
    QSlider *seek;
    QLabel *time;
    QTimer timer;
    QElapsedTimer clock;
    int startMinute=-1;
    double factor=1,position=0;
    qint64 duration=0,lastNs=0;
    bool active=false;
    void tick();
    void display();
    void updateButton();
};
