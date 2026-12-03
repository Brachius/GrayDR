QT = core testlib
QT -= gui
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-task-lua

INCLUDEPATH += ../engine
SOURCES += tst_engine_task_lua.cpp

include(../engine/core.pri)

contains(QT, gui): error("Cooperative task Lua integration must not link Qt Gui")
contains(QT, widgets): error("Cooperative task Lua integration must not link Qt Widgets")
