QT = core testlib
QT -= gui
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-lua-file-safety

INCLUDEPATH += ../engine
SOURCES += tst_engine_lua_file_safety.cpp

include(../engine/core.pri)

win32:LIBS += -lpsapi

contains(QT, gui): error("Lua file-safety harness must not link Qt Gui")
contains(QT, widgets): error("Lua file-safety harness must not link Qt Widgets")
