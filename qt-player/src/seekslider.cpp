#include "seekslider.h"

#include <QMouseEvent>
#include <QStyle>
#include <QStyleOptionSlider>

SeekSlider::SeekSlider(QWidget *parent)
    : QSlider(Qt::Horizontal, parent)
{
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
}

void SeekSlider::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || maximum() <= minimum()) {
        QSlider::mousePressEvent(event);
        return;
    }

    // Setting the slider down before the value makes QSlider emit
    // sliderPressed() and then sliderMoved(), which the window uses to show
    // a live preview of the target time while dragging.
    setSliderDown(true);
    setValue(valueFromPosition(event->position()));
    event->accept();
}

void SeekSlider::mouseMoveEvent(QMouseEvent *event)
{
    if (!isSliderDown() || maximum() <= minimum()) {
        QSlider::mouseMoveEvent(event);
        return;
    }

    setValue(valueFromPosition(event->position()));
    event->accept();
}

void SeekSlider::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !isSliderDown()) {
        QSlider::mouseReleaseEvent(event);
        return;
    }

    setValue(valueFromPosition(event->position()));
    setSliderDown(false);
    event->accept();
}

int SeekSlider::valueFromPosition(const QPointF &position) const
{
    QStyleOptionSlider option;
    initStyleOption(&option);

    const QRect groove = style()->subControlRect(
        QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, this);
    const QRect handle = style()->subControlRect(
        QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);

    const int sliderMin = groove.x();
    const int sliderMax = groove.right() - handle.width() + 1;
    const int span = sliderMax - sliderMin;
    const int offset = qRound(position.x()) - handle.width() / 2 - sliderMin;

    return QStyle::sliderValueFromPosition(
        minimum(), maximum(), offset, span, option.upsideDown);
}
