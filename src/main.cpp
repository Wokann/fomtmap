#include "preferences.h"
#include "editor.h"

#include <QApplication>
#include <QComboBox>
#include <QCommandLineParser>
#include <QSettings>
#include <QTimer>

int main(int argc, char *argv[])
{
#if QT_VERSION < QT_VERSION_CHECK(6,0,0)
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif
    QApplication app(argc, argv);
    app.setOrganizationName("FoMT");
    app.setApplicationName("fomtmap");
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addPositionalArgument("folder", "FoMT source tree", "[folder]");
    parser.addOption({"region", "jp, us, eu, de", "region"});
    parser.addOption({"localization", "Game text directory under text/ (defaults to cartridge region)", "code"});
    parser.addOption({"language", "Interface language code from language/*.<code>.json", "language"});
    parser.addOption({"map", "Layout folder name", "map"});
    parser.process(app);

    selectSettingsFile();
    auto settings=editorSettings();
    const QString region = parser.isSet("region") ? parser.value("region") :
        settings.value("region", "jp").toString();
    const QString folder=parser.positionalArguments().value(0);
    Editor editor(parser.value("language"));
    if (parser.isSet("region") && folder.isEmpty())
        editor.findChild<QComboBox*>("region")->setCurrentText(region.toUpper());
    editor.show();
    if (!folder.isEmpty())
        QTimer::singleShot(0, &editor, [&] { editor.openProject(folder, region, parser.value("map"),parser.value("localization")); });
    return app.exec();
}
