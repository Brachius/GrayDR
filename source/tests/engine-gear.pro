QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-gear

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_gear.cpp \
    ../engine/gearconfiguration.cpp \
    ../engine/weaponskillparse.cpp

HEADERS += \
    ../engine/gearconfiguration.h \
    ../engine/weaponskillparse.h

contains(QT, gui): error("Gear harness must not link Qt Gui")
contains(QT, widgets): error("Gear harness must not link Qt Widgets")
