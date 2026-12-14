#include "preferences.h"
#include "routeplayer.h"
#include "language.h"
#include <QtWidgets>
#include <cmath>

RoutePlayer::RoutePlayer(const Language &language,const QString &playName):t(language)
{
    auto row=new QHBoxLayout(this);
    row->setContentsMargins(0,0,0,0);
    row->setSpacing(5);
    auto control=[&](QString name,QStyle::StandardPixmap icon){
        auto button=new QPushButton;
        button->setObjectName(name);
        button->setIcon(style()->standardIcon(icon));
        row->addWidget(button);
        return button;
    };
    play=control(playName,QStyle::SP_MediaPlay);
    halt=control("stopPlayback",QStyle::SP_MediaStop);
    loop=new QCheckBox;
    loop->setObjectName("loopPlayback");
    loop->setChecked(true);
    row->addWidget(loop);
    slower=control("slower",QStyle::SP_MediaSeekBackward);
    rate=new QComboBox;
    rate->setObjectName("previewRate");
    for (double speed:{0.25,0.5,1.0,2.0,4.0,8.0}) rate->addItem(QString::number(speed)+"×",speed);
    rate->setCurrentIndex(2);
    row->addWidget(rate);
    faster=control("faster",QStyle::SP_MediaSeekForward);
    seek=new QSlider(Qt::Horizontal);
    seek->setObjectName("timeline");
    seek->setMinimumWidth(65);
    row->addWidget(seek,1);
    time=new QLabel;
    time->setObjectName("elapsedTime");
    time->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    row->addWidget(time);
    translate();
    connect(play,&QPushButton::clicked,this,[this]{
        if (timer.isActive()) { pause(); return; }
        playNow();
    });
    connect(halt,&QPushButton::clicked,this,&RoutePlayer::stop);
    connect(slower,&QPushButton::clicked,this,[this]{rate->setCurrentIndex(rate->currentIndex()-1);});
    connect(faster,&QPushButton::clicked,this,[this]{rate->setCurrentIndex(rate->currentIndex()+1);});
    connect(rate,&QComboBox::currentIndexChanged,this,[this](int index){
        if (timer.isActive()) tick();
        factor=rate->currentData().toDouble();
        slower->setEnabled(index>0);
        faster->setEnabled(index+1<rate->count());
        display();
    });
    connect(seek,&QSlider::valueChanged,this,[this](int frame){
        seekTo(frame);
    });
    connect(&timer,&QTimer::timeout,this,&RoutePlayer::tick);
    const auto key="ui/"+playName+"/";
    loop->setChecked(editorSettings().value(key+"loop",true).toBool());
    const int index=rate->findData(editorSettings().value(key+"speed",1.0).toDouble());
    if (index>=0) rate->setCurrentIndex(index);
    connect(loop,&QCheckBox::toggled,this,[key](bool on){editorSettings().setValue(key+"loop",on);});
    connect(rate,&QComboBox::currentIndexChanged,this,[this,key]{
        editorSettings().setValue(key+"speed",speed());
    });
    setDuration(0);
}

void RoutePlayer::translate()
{
    updateButton();
    halt->setToolTip(t("Stop"));
    halt->setAccessibleName(t("Stop"));
    loop->setText(t("Loop"));
    slower->setToolTip(t("Slower"));
    faster->setToolTip(t("Faster"));
    slower->setAccessibleName(t("Slower"));
    faster->setAccessibleName(t("Faster"));
    rate->setToolTip(t("Playback speed"));
    seek->setToolTip(t("Seek"));
}

void RoutePlayer::updateButton()
{
    bool running=timer.isActive();
    play->setText(t(running?"Pause":"Play"));
    play->setIcon(style()->standardIcon(running?QStyle::SP_MediaPause:QStyle::SP_MediaPlay));
}

void RoutePlayer::setDuration(qint64 frames)
{
    timer.stop();
    position=0;
    duration=frames;
    active=false;
    setEnabled(frames>0);
    const QSignalBlocker guard(seek);
    seek->setRange(0,int(frames));
    updateButton();
    display();
}

void RoutePlayer::seekTo(qint64 frame)
{
    if (!duration) return;
    active=true;
    position=qBound(qint64(0),frame,duration);
    lastNs=0;
    clock.start();
    display();
}

void RoutePlayer::playNow()
{
    if (duration<=0 || timer.isActive()) return;
    if (position>=duration) position=0;
    active=true;
    lastNs=0;
    clock.start();
    timer.start(16);
    updateButton();
    display();
}

void RoutePlayer::pause()
{
    if (!timer.isActive()) return;
    timer.stop();
    updateButton();
}

void RoutePlayer::stop()
{
    setDuration(duration);
    if (reset) reset();
}

void RoutePlayer::tick()
{
    // Integrate elapsed time at the old rate before switching speeds.
    const qint64 now=clock.nsecsElapsed();
    const qint64 delta=now-lastNs;
    lastNs=now;
    if (seek->isSliderDown()) return;
    position+=delta*60.0e-9*factor;
    if (position>=duration) {
        if (loop->isChecked()) position=std::fmod(position,double(duration));
        else { pause(); position=duration; }
    }
    display();
}

void RoutePlayer::display()
{
    const QSignalBlocker guard(seek);
    seek->setValue(int(position));
    halt->setEnabled(active);
    auto stamp=[](qint64 frames){
        return QString("%1:%2.%3").arg(frames/3600,2,10,QChar('0'))
            .arg(frames/60%60,2,10,QChar('0')).arg(frames/6%10);
    };
    if (startMinute>=0)
        time->setText(QTime(6,0).addSecs(60*(startMinute+int(position/25))).toString("HH:mm"));
    else time->setText(stamp(qint64(position))+" / "+stamp(duration));
    if (active && draw && duration>0) draw(qMin(qint64(position),duration-1));
}
