#pragma once
#include <QCoreApplication>
#include <QSettings>
#include <QStandardPaths>
#include <utility>

inline QString settingsFile;
#if QT_VERSION < QT_VERSION_CHECK(6,0,0)
class EditorSettings final : public QSettings {
public:
    template<class... Args>
    explicit EditorSettings(Args&&... args) : QSettings(std::forward<Args>(args)...) {
        setIniCodec("UTF-8"); // Match Qt 6 when switching builds.
    }
};
#else
using EditorSettings=QSettings;
#endif

inline EditorSettings editorSettings()
{
    if (settingsFile.isEmpty()) return EditorSettings(QSettings::IniFormat,QSettings::UserScope,
        QCoreApplication::organizationName(),QCoreApplication::applicationName());
    return EditorSettings(settingsFile,QSettings::IniFormat);
}

inline void selectSettingsFile()
{
    const auto root=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/fomtmap";
    settingsFile=root+"/fomtmap.ini";
}
