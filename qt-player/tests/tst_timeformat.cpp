#include <QtTest>

#include "timeformat.h"

class TimeFormatTest : public QObject
{
    Q_OBJECT

private slots:
    void unknownDuration();
    void secondsAndMinutes();
    void hours();
    void truncatesMilliseconds();
};

void TimeFormatTest::unknownDuration()
{
    QCOMPARE(formatTime(-1), QStringLiteral("--:--"));
}

void TimeFormatTest::secondsAndMinutes()
{
    QCOMPARE(formatTime(0), QStringLiteral("00:00"));
    QCOMPARE(formatTime(999), QStringLiteral("00:00"));
    QCOMPARE(formatTime(1000), QStringLiteral("00:01"));
    QCOMPARE(formatTime(59'999), QStringLiteral("00:59"));
    QCOMPARE(formatTime(60'000), QStringLiteral("01:00"));
    QCOMPARE(formatTime(3'599'000), QStringLiteral("59:59"));
}

void TimeFormatTest::hours()
{
    QCOMPARE(formatTime(3'600'000), QStringLiteral("1:00:00"));
    QCOMPARE(formatTime(36'000'000), QStringLiteral("10:00:00"));
}

void TimeFormatTest::truncatesMilliseconds()
{
    QCOMPARE(formatTime(12'999), QStringLiteral("00:12"));
}

QTEST_APPLESS_MAIN(TimeFormatTest)

#include "tst_timeformat.moc"
