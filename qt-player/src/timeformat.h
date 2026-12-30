#pragma once

#include <QString>
#include <QtGlobal>

// Formats a millisecond duration as mm:ss, or h:mm:ss when it reaches an hour.
// A negative value means "unknown" and is displayed as --:--.
QString formatTime(qint64 milliseconds);
