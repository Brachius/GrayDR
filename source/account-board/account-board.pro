# Account Board (2026-09-15): a standalone window that shows, on demand,
# whether each character is connected, what it is running, and the last
# lines of its story. It never talks to GrayDR; it only READS the session
# log files GrayDR already writes, so it costs the game windows nothing.
QT += core gui widgets
CONFIG += qt warn_on depend_includepath c++11
CONFIG -= console

TEMPLATE = app
TARGET = AccountBoard
DESTDIR = $$OUT_PWD

SOURCES += \
    main.cpp \
    boardwindow.cpp \
    boardsettings.cpp \
    logsnapshot.cpp

HEADERS += \
    boardwindow.h \
    boardsettings.h \
    logsnapshot.h
