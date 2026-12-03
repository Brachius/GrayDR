QT += testlib core network xml
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-inventory

INCLUDEPATH += $$PWD/../engine $$PWD/../gui
LUA_SRC_DIR = $$clean_path($$PWD/../../../sources/lua-5.4.7/src)
INCLUDEPATH += $$LUA_SRC_DIR
LUA_SOURCES = $$files($$LUA_SRC_DIR/*.c)
LUA_SOURCES -= $$LUA_SRC_DIR/lua.c $$LUA_SRC_DIR/luac.c

SOURCES += \
    tst_engine_inventory.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/sessionstate.cpp \
    ../engine/parsersignalbridge.cpp \
    ../gui/xml/xmlparserthread.cpp \
    ../gui/gamedatacontainer.cpp \
    ../gui/textutils.cpp \
    $$LUA_SOURCES

HEADERS += \
    ../engine/skillstateparser.h \
    ../engine/sessionstate.h \
    ../engine/parsersignalbridge.h \
    ../gui/xml/xmlparserthread.h \
    ../gui/gamedatacontainer.h \
    ../gui/textutils.h
