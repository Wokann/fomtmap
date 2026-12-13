#include "editor.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QSettings>
#include <QTimer>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setOrganizationName("FoMT");
    app.setApplicationName("fomtmap");
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addPositionalArgument("folder", "FoMT source tree", "[folder]");
    parser.addOption({"region", "jp, us, eu, de", "region"});
    parser.addOption({"language", "zh_CN, en, ja, de", "language"});
    parser.addOption({"map", "Layout folder name", "map"});
    parser.process(app);

    QSettings settings;
    const QString region = parser.isSet("region") ? parser.value("region") :
        settings.value("region", "jp").toString();
    QString folder = parser.positionalArguments().value(0);
    if (folder.isEmpty()) {
        folder = settings.value("root").toString();
        if (!QFileInfo::exists(folder + "/src/map_data.cc")) folder.clear();
    }
    Editor editor(parser.value("language"));
    editor.show();
    if (!folder.isEmpty())
        QTimer::singleShot(0, &editor, [&] { editor.openProject(folder, region, parser.value("map")); });
    return app.exec();
}
