QT = core testlib
QT -= gui
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-lua-preemption

INCLUDEPATH += ../engine
SOURCES += tst_engine_lua_preemption.cpp

include(../engine/core.pri)

contains(QT, gui): error("Lua preemption integration must not link Qt Gui")
contains(QT, widgets): error("Lua preemption integration must not link Qt Widgets")
