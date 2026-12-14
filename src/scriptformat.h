#pragma once

#include <QFileInfo>
#include <QString>

// Select a single script dialect for the project. Never mix two registries.
struct ScriptFormat {
    explicit ScriptFormat(const QString &root)
        : modern(QFileInfo::exists(root+"/include/fomt_scripts.h") ||
                 !QFileInfo::exists(root+"/data/scripts/fomt_scripts.mary.h")) {}

    const bool modern;
    const QString header = modern ? ".h" : ".mary.h";
    const QString source = modern ? ".script.c" : ".mary.c";
    const QString table = modern ? "include/fomt_scripts.h" : "data/scripts/fomt_scripts.mary.h";
    const QString jump = modern ? "JumpToScript" : "CallScript";

    static QString constants(const QString &root,const QString &topic)
    {
        const auto path=root+"/include/constants/"+topic+".h";
        if (QFileInfo::exists(path)) return path;
        const auto shared=root+"/include/fomt_constants.h";
        return QFileInfo::exists(shared)?shared:root+"/include/fomt_constants.mary.h";
    }
};
