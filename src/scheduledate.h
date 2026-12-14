#pragma once

#include <QString>
#include <QRegularExpression>
#include <QStringList>

// Preview the ordinary Select*Schedule branches. Unspecified story flags,
// rival events, work orders and friendship are at their initial values.
struct ScheduleDate {
    int year=1, season=-1, day=2, weather=0;
    QString spouse;
    int child=0; // 0 absent, 1 under 60 days, 2 older
    bool working=false, winery=false, lou=false, van=false;

    int weekday() const { return ((year%7+6)*120+season*30+day-1)%7; }
    bool festival() const {
        // gNpcFestivalScheduleDates in npc_schedule.cc (one-based days here).
        switch (season*30+day) {
        case 1: case 18: case 22: case 31: case 37: case 50: case 54:
        case 63: case 69: case 73: case 78: case 81: case 114: case 120: return true;
        default: return false;
        }
    }

    // Return the selector index, including the null choice (0). -1 leaves
    // all candidates available for unknown or newly added characters.
    int choice(const QString &name) const {
        if (season<0) return -1;
        const int w=weekday();
        const bool fest=festival(), sun=weather==0, fall=season==2;
        const bool home=fest || weather>=3;
        if (name=="child") {
            if (!child || spouse.isEmpty()) return 0;
            if (child==2) return 4;
            if (spouse=="goddess") return 3;
            if (fall && day==13) return 5;
            if (home) return 2;
            if (spouse=="mary") return w==1?2:1;
            if (spouse=="elli") return w==3?2:1;
            if (!working || (spouse!="ann" && w==0) || (spouse=="karen" && w==2)) return 2;
            return 1;
        }
        if (name==spouse) {
            if (fall && day==13) return name=="elli"?15:(name=="karen" || name=="popuri"?22:17);
            if (fall && day==9 && name!="popuri") return name=="elli"?14:(name=="karen"?21:16);
            if (name=="mary") return home?(child?14:15):(child?10:12)+(w==1);
            if (name=="elli") return home?(child?12:13):(child?8:10)+(w==3);
            if (name=="ann") return (home?12:8)+(child?0:2)+working;
            if (name=="karen") return home?17+(child?0:2)+working:
                11+(child?0:3)+(working?1+(w==0 || w==2):0);
            if (name=="popuri") return home?12+(child?0:2)+working:
                6+(child?0:3)+(working?1+(w==0):0);
        }
        if (name=="kai") return season!=1?0:fest?4:w==0?(sun?2:3):1;
        if (name=="lou") return lou && w==0;
        if (name=="van") return van && w==3;
        if (name=="cliff") {
            if (!winery && (year>1 || (season==3 && day>28))) return 0;
            if (fest) return 4;
            if (!winery) return 1;
            return year==1 && fall && day==15?2:(w==6?3:2);
        }
        if (name=="won") return fest?2:int(year>1 || season!=0 || day>2);
        if (name=="doug") return fest?2:fall && day==5 && spouse!="ann"?3:1;
        if (name=="ann") return fall && day==5?5:fest?6:sun?1:2;
        if (name=="elli") return fest?5:w==3?2:1;
        if (name=="carter") return fall && day==3?9:fest?8:w==1 || w==3 || !sun?1:2;
        if (name=="anna") return fest?5:(w==1?3:1)+!sun;
        if (name=="mary") return fest?8:w==1?(sun?2:3):1;
        if (name=="barley" || name=="basil") return fest?4:w==1?(sun?2:3):1;
        if (name=="doctor") return fest?4:w==3?(sun?2:3):1;
        if (name=="saibara") return fest?4:w==4?(sun?2:3):1;
        if (name=="duke") return fest?5:1+2*winery+(w==6);
        if (name=="manna") return fest?5:!sun?2:w==6?(winery?4:3):1;
        if (name=="ellen" || name=="harris" || name=="zack") return fest?2:1;
        if (name=="gotz") return fest?5:w==0?4:w==6?3:w>=4?2:1;
        if (name=="gray") return fest?8:1;
        if (name=="jeff") return fest?4:w==2?2:w==0?3:1;
        if (name=="karen") return fest?8:w==0?3:(w==2?4:1)+!sun;
        if (name=="lillia") return fest?3:w==0?2:1;
        if (name=="may") return fest?5:fall && day==30?6:!sun?4:w==1?1:w==3?2:3;
        if (name=="popuri") return fall && day==30?17:fest?16:w==0?(sun?(season==1?5:3):4):sun?1:2;
        if (name=="rick" || name=="sasha") return fest?4:!sun?2:w==2?3:1;
        if (name=="stu") return fall && day==30?5:fest?4:w==1 || w==3?3:sun?1:2;
        if (name=="thomas") return fest?6:w==6?(sun?2:3):w==0?(sun?4:5):1;
        return -1;
    }

    // Follow table_choices -> table_storage -> entries_N in the opened project.
    static QStringList tables(const QString &body) {
        static const QRegularExpression choiceBlock(R"(\.table_choices,?\s*\},\s*(?://[^\n]*\n\s*)?\{([^}]+)\})");
        static const QRegularExpression pointer(R"(nullptr|\.table_storage\[(\d+)\])");
        static const QRegularExpression entry(R"(\.entries_(\d+)\s*\})");
        QStringList storage, result;
        for (auto i=entry.globalMatch(body);i.hasNext();) storage<<i.next().captured(1);
        const auto block=choiceBlock.match(body).captured(1);
        for (auto i=pointer.globalMatch(block);i.hasNext();) {
            const auto m=i.next();
            result<<(m.captured(0)=="nullptr"?QStringLiteral("-"):storage.value(m.captured(1).toInt()));
        }
        return result;
    }
};
