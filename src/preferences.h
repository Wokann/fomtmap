#pragma once
#include <QCoreApplication>
#include <QSettings>
#include <QStandardPaths>

inline QString settingsFile;
inline QSettings editorSettings()
{
    if (settingsFile.isEmpty()) return QSettings(QSettings::IniFormat,QSettings::UserScope,
        QCoreApplication::organizationName(),QCoreApplication::applicationName());
    return QSettings(settingsFile,QSettings::IniFormat);
}

inline void selectSettingsFile()
{
    const auto root=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/fomtmap";
    settingsFile=root+"/fomtmap.ini";
}
