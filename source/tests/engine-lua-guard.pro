QT = core testlib
QT -= gui
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-lua-guard

LUA_SRC_DIR = $$clean_path($$PWD/../../../sources/lua-5.4.7/src)
INCLUDEPATH += ../engine $$LUA_SRC_DIR
LUA_SOURCES = $$files($$LUA_SRC_DIR/*.c)
LUA_SOURCES -= $$LUA_SRC_DIR/lua.c $$LUA_SRC_DIR/luac.c

HEADERS += ../engine/luaexecutionguard.h
SOURCES += \
    tst_engine_lua_guard.cpp \
    ../engine/luaexecutionguard.cpp \
    $$LUA_SOURCES

contains(QT, gui): error("Lua execution guard harness must not link Qt Gui")
contains(QT, widgets): error("Lua execution guard harness must not link Qt Widgets")
