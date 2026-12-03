QT += testlib core network xml gui widgets
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-state

INCLUDEPATH += \
    $$PWD/../gui \
    $$PWD/../engine
DEPENDPATH += $$PWD/../gui

SOURCES += tst_engine_state.cpp

include(../gui/xml/xml.pri)
include(../engine/engine.pri)

SOURCES += \
    $$PWD/../gui/textutils.cpp \
    $$PWD/../gui/gamedatacontainer.cpp \
    $$PWD/../gui/hyperlinkutils.cpp

HEADERS += \
    $$PWD/../gui/textutils.h \
    $$PWD/../gui/gamedatacontainer.h \
    $$PWD/../gui/hyperlinkutils.h
