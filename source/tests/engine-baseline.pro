QT += testlib xml gui widgets
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-baseline

INCLUDEPATH += $$PWD/../gui
INCLUDEPATH += $$PWD/../engine
DEPENDPATH += $$PWD/../gui

SOURCES += tst_engine_baseline.cpp

include(../gui/xml/xml.pri)

SOURCES += \
    $$PWD/../gui/textutils.cpp \
    $$PWD/../gui/gamedatacontainer.cpp \
    $$PWD/../gui/hyperlinkutils.cpp

HEADERS += \
    $$PWD/../gui/textutils.h \
    $$PWD/../gui/gamedatacontainer.h \
    $$PWD/../gui/hyperlinkutils.h
