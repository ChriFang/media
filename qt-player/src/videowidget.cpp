#include "videowidget.h"

#include <QMouseEvent>

VideoWidget::VideoWidget(QWidget *parent)
    : QVideoWidget(parent)
{
    setAspectRatioMode(Qt::KeepAspectRatio);
    setFocusPolicy(Qt::NoFocus);
    setMinimumSize(320, 180);
}

void VideoWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        emit doubleClicked();
        event->accept();
        return;
    }

    QVideoWidget::mouseDoubleClickEvent(event);
}
