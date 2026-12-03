QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-domain-state

INCLUDEPATH += $$PWD/../engine
SOURCES += tst_engine_domain_state.cpp

include(../engine/core.pri)

contains(QT, gui): error("Typed domain-state core must not link Qt Gui")
contains(QT, widgets): error("Typed domain-state core must not link Qt Widgets")
