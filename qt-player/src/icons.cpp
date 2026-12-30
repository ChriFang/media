#include "icons.h"

#include <QColor>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace {

constexpr int kIconCanvas = 96;
constexpr qreal kIconScale = kIconCanvas / 24.0;

void drawSkipIcon(QPainter &painter, const QColor &color)
{
    QPainterPath path;
    path.moveTo(13.5, 5.0);
    path.lineTo(13.5, 19.0);
    path.lineTo(6.5, 12.0);
    path.closeSubpath();

    path.moveTo(20.5, 5.0);
    path.lineTo(20.5, 19.0);
    path.lineTo(13.5, 12.0);
    path.closeSubpath();

    painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(color);
    painter.drawPath(path);
}

void drawVolumeSpeaker(QPainter &painter, const QColor &color)
{
    QPainterPath speaker;
    speaker.moveTo(3.5, 9.2);
    speaker.lineTo(7.2, 9.2);
    speaker.lineTo(11.8, 5.4);
    speaker.lineTo(11.8, 18.6);
    speaker.lineTo(7.2, 14.8);
    speaker.lineTo(3.5, 14.8);
    speaker.closeSubpath();

    painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(color);
    painter.drawPath(speaker);
}

void drawShape(QPainter &painter, PlayerIcon icon, const QColor &color)
{
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));

    switch (icon) {
    case PlayerIcon::Play: {
        QPainterPath path;
        path.moveTo(8.5, 5.3);
        path.lineTo(19.2, 12.0);
        path.lineTo(8.5, 18.7);
        path.closeSubpath();
        painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(color);
        painter.drawPath(path);
        break;
    }
    case PlayerIcon::Pause:
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(6.5, 5.0, 4.0, 14.0), 1.5, 1.5);
        painter.drawRoundedRect(QRectF(13.5, 5.0, 4.0, 14.0), 1.5, 1.5);
        break;
    case PlayerIcon::Stop:
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(6.0, 6.0, 12.0, 12.0), 2.0, 2.0);
        break;
    case PlayerIcon::SeekBackward:
        drawSkipIcon(painter, color);
        break;
    case PlayerIcon::SeekForward:
        painter.save();
        painter.translate(24.0, 0.0);
        painter.scale(-1.0, 1.0);
        drawSkipIcon(painter, color);
        painter.restore();
        break;
    case PlayerIcon::Volume:
        drawVolumeSpeaker(painter, color);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(color, 1.7, Qt::SolidLine, Qt::RoundCap));
        painter.drawArc(QRectF(13.0, 8.2, 6.6, 7.6), -55 * 16, 110 * 16);
        painter.drawArc(QRectF(15.2, 5.8, 8.2, 12.4), -50 * 16, 100 * 16);
        break;
    case PlayerIcon::Muted:
        drawVolumeSpeaker(painter, color);
        painter.setPen(QPen(color, 1.9, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(15.4, 9.4), QPointF(20.6, 14.6));
        painter.drawLine(QPointF(20.6, 9.4), QPointF(15.4, 14.6));
        break;
    case PlayerIcon::Fullscreen: {
        QPainterPath path;
        path.moveTo(4.5, 9.5);
        path.lineTo(4.5, 4.5);
        path.lineTo(9.5, 4.5);
        path.moveTo(14.5, 4.5);
        path.lineTo(19.5, 4.5);
        path.lineTo(19.5, 9.5);
        path.moveTo(19.5, 14.5);
        path.lineTo(19.5, 19.5);
        path.lineTo(14.5, 19.5);
        path.moveTo(9.5, 19.5);
        path.lineTo(4.5, 19.5);
        path.lineTo(4.5, 14.5);
        painter.drawPath(path);
        break;
    }
    case PlayerIcon::ExitFullscreen: {
        QPainterPath path;
        path.moveTo(9.5, 4.5);
        path.lineTo(9.5, 9.5);
        path.lineTo(4.5, 9.5);
        path.moveTo(14.5, 4.5);
        path.lineTo(14.5, 9.5);
        path.lineTo(19.5, 9.5);
        path.moveTo(19.5, 14.5);
        path.lineTo(14.5, 14.5);
        path.lineTo(14.5, 19.5);
        path.moveTo(4.5, 14.5);
        path.lineTo(9.5, 14.5);
        path.lineTo(9.5, 19.5);
        painter.drawPath(path);
        break;
    }
    case PlayerIcon::Open: {
        QPainterPath folder;
        folder.moveTo(3.4, 18.0);
        folder.lineTo(3.4, 6.8);
        folder.cubicTo(3.4, 5.9, 4.1, 5.2, 5.0, 5.2);
        folder.lineTo(8.7, 5.2);
        folder.lineTo(10.6, 7.3);
        folder.lineTo(19.0, 7.3);
        folder.cubicTo(19.9, 7.3, 20.6, 8.0, 20.6, 8.9);
        folder.lineTo(20.6, 18.0);
        folder.cubicTo(20.6, 18.9, 19.9, 19.6, 19.0, 19.6);
        folder.lineTo(5.0, 19.6);
        folder.cubicTo(4.1, 19.6, 3.4, 18.9, 3.4, 18.0);
        folder.closeSubpath();

        painter.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(color);
        painter.drawPath(folder);
        break;
    }
    }
}

QPixmap renderIcon(PlayerIcon icon, const QColor &color)
{
    QPixmap pixmap(kIconCanvas, kIconCanvas);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.scale(kIconScale, kIconScale);
    drawShape(painter, icon, color);
    return pixmap;
}

} // namespace

QIcon makePlayerIcon(PlayerIcon icon)
{
    QIcon result;
    const QPixmap normal = renderIcon(icon, QColor(0xe8, 0xec, 0xf2));
    const QPixmap disabled = renderIcon(icon, QColor(0x7b, 0x85, 0x95));
    result.addPixmap(normal, QIcon::Normal, QIcon::Off);
    result.addPixmap(normal, QIcon::Normal, QIcon::On);
    result.addPixmap(disabled, QIcon::Disabled, QIcon::Off);
    result.addPixmap(disabled, QIcon::Disabled, QIcon::On);
    return result;
}

QIcon makeAppIcon()
{
    constexpr int size = 256;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient gradient(0, 0, size, size);
    gradient.setColorAt(0.0, QColor(0x66, 0xa3, 0xff));
    gradient.setColorAt(1.0, QColor(0x25, 0x63, 0xeb));

    painter.setPen(Qt::NoPen);
    painter.setBrush(gradient);
    painter.drawRoundedRect(QRectF(12, 12, size - 24, size - 24), 54, 54);

    QPainterPath play;
    play.moveTo(98, 68);
    play.lineTo(186, 128);
    play.lineTo(98, 188);
    play.closeSubpath();
    painter.setBrush(Qt::white);
    painter.drawPath(play);

    return QIcon(pixmap);
}
