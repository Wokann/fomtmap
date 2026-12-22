#pragma once

#include <QFileInfo>
#include <QDir>
#include <stdexcept>
#include <QString>

// Select a single script dialect for the project. Never mix two registries.
struct ScriptFormat {
    explicit ScriptFormat(const QString &root)
        : prefix(registryPrefix(root)),
          modern(!prefix.isEmpty() || !QFileInfo::exists(root+"/data/scripts/fomt_scripts.mary.h")) {}

    static QString registryPrefix(const QString &root)
    {
        const auto files=QDir(root+"/include").entryList({"*_scripts.h"},QDir::Files|QDir::NoSymLinks);
        if (files.size()>1) throw std::runtime_error(("Ambiguous script tables: "+files.join(", ")).toStdString());
        return files.isEmpty()?QString():files.first().chopped(10);
    }
    const QString prefix;

    const bool modern;
    const QString header = modern ? ".h" : ".mary.h";
    const QString source = modern ? ".script.c" : ".mary.c";
    const QString stem = prefix.isEmpty() ? "fomt" : prefix;
    const QString table = modern ? "include/"+stem+"_scripts.h" : "data/scripts/fomt_scripts.mary.h";
    const QString jump = modern ? "JumpToScript" : "CallScript";
    QStringList headers() const
    {
        return {stem+"_constants"+header,stem+"_callables"+header,stem+"_scripts"+header};
    }

    static QString constants(const QString &root,const QString &topic)
    {
        const auto path=root+"/include/constants/"+topic+".h";
        if (QFileInfo::exists(path)) return path;
        const auto shared=root+"/include/"+ScriptFormat(root).stem+"_constants.h";
        return QFileInfo::exists(shared)?shared:root+"/include/fomt_constants.mary.h";
    }
};
