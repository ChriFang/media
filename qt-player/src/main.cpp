#include "icons.h"
#include "mainwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QPalette>
#include <QStyleFactory>

namespace {

QPalette createDarkPalette()
{
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(0x14, 0x18, 0x1f));
    palette.setColor(QPalette::WindowText, QColor(0xe8, 0xec, 0xf2));
    palette.setColor(QPalette::Base, QColor(0x10, 0x13, 0x19));
    palette.setColor(QPalette::AlternateBase, QColor(0x1b, 0x20, 0x29));
    palette.setColor(QPalette::ToolTipBase, QColor(0x24, 0x2a, 0x34));
    palette.setColor(QPalette::ToolTipText, QColor(0xee, 0xf1, 0xf6));
    palette.setColor(QPalette::Text, QColor(0xe8, 0xec, 0xf2));
    palette.setColor(QPalette::Button, QColor(0x25, 0x2b, 0x35));
    palette.setColor(QPalette::ButtonText, QColor(0xe8, 0xec, 0xf2));
    palette.setColor(QPalette::BrightText, Qt::white);
    palette.setColor(QPalette::Link, QColor(0x7f, 0xb0, 0xff));
    palette.setColor(QPalette::Highlight, QColor(0x2f, 0x6f, 0xd6));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::PlaceholderText, QColor(0x77, 0x80, 0x8f));
    palette.setColor(QPalette::Light, QColor(0x3a, 0x43, 0x52));
    palette.setColor(QPalette::Midlight, QColor(0x30, 0x38, 0x45));
    palette.setColor(QPalette::Mid, QColor(0x1b, 0x20, 0x29));
    palette.setColor(QPalette::Dark, QColor(0x0c, 0x0f, 0x14));
    palette.setColor(QPalette::Shadow, Qt::black);

    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x6f, 0x78, 0x87));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6f, 0x78, 0x87));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6f, 0x78, 0x87));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(0x39, 0x41, 0x50));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(0x9a, 0xa3, 0xb2));
    return palette;
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("qt-mp4-player"));
    QCoreApplication::setApplicationVersion(QStringLiteral(PLAYER_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("qt-mp4-player"));

    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QApplication::setPalette(createDarkPalette());
    QApplication::setWindowIcon(makeAppIcon());

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QCoreApplication::translate("main", "使用 Qt 6 实现的轻量 MP4 播放器"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("file"),
        QCoreApplication::translate("main", "要播放的 MP4 文件"),
        QStringLiteral("[file]"));
    parser.process(app);

    MainWindow window;
    window.show();

    const QStringList files = parser.positionalArguments();
    if (!files.isEmpty())
        window.openFile(files.constFirst());

    return app.exec();
}
