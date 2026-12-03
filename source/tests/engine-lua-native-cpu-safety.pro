QT = core testlib
QT -= gui
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-lua-native-cpu-safety

INCLUDEPATH += ../engine
SOURCES += tst_engine_lua_native_cpu_safety.cpp

include(../engine/core.pri)

win32:LIBS += -lpsapi

contains(QT, gui): error("Lua native-CPU harness must not link Qt Gui")
contains(QT, widgets): error("Lua native-CPU harness must not link Qt Widgets")
