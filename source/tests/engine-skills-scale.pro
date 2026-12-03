QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-skills-scale

INCLUDEPATH += $$PWD/../engine
SOURCES += tst_engine_skills_scale.cpp

include(../engine/core.pri)

contains(QT, gui): error("Skill scale harness must not link Qt Gui")
contains(QT, widgets): error("Skill scale harness must not link Qt Widgets")
win32:LIBS += -lpsapi
