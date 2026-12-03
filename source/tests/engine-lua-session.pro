QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-lua-session

INCLUDEPATH += $$PWD/../engine
SOURCES += tst_engine_lua_session.cpp

include(../engine/core.pri)

contains(QT, gui): error("Lua session harness must not link Qt Gui")
contains(QT, widgets): error("Lua session harness must not link Qt Widgets")
