QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-skills

INCLUDEPATH += $$PWD/../engine
SOURCES += tst_engine_skills.cpp

include(../engine/core.pri)

contains(QT, gui): error("Typed skill-state core must not link Qt Gui")
contains(QT, widgets): error("Typed skill-state core must not link Qt Widgets")
