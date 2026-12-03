QT = core sql testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-game-data-lua

include(../engine/pcre2.pri)
QT += sql
SOURCES += ../engine/financialledgerstore.cpp ../engine/luaprofitmodule.cpp
HEADERS += ../engine/financialledgerstore.h ../engine/luaprofitmodule.h

INCLUDEPATH += $$PWD/../engine $$PWD/../gamedata
LUA_SRC_DIR = $$clean_path($$PWD/../../../sources/lua-5.4.7/src)
INCLUDEPATH += $$LUA_SRC_DIR
LUA_SOURCES = $$files($$LUA_SRC_DIR/*.c)
LUA_SOURCES -= $$LUA_SRC_DIR/lua.c $$LUA_SRC_DIR/luac.c

SOURCES += \
    tst_engine_game_data_lua.cpp \
    ../gamedata/packagedgamedataruntime.cpp \
    ../gamedata/cachinggamedataservice.cpp \
    ../gamedata/sqlitegamedataservice.cpp \
    ../engine/gamedataservice.cpp \
    ../engine/eventsequence.cpp \
    ../engine/domainstate.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/cooperativetasks.cpp \
    ../engine/luaexecutionguard.cpp \
    ../engine/configurationservice.cpp \
    ../engine/luaconfigurationmodule.cpp \
    ../engine/luagamedatamodule.cpp \
    ../engine/travelgraph.cpp \
    ../engine/luatravelmodule.cpp \
    ../engine/travelexecutor.cpp \
    ../engine/crossingprocedures.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp \
    ../engine/travelsession.cpp \
    ../engine/roommarks.cpp \
    ../engine/luaengine.cpp \
    ../engine/gearconfiguration.cpp \
    ../engine/scriptvarsstore.cpp \
    ../engine/luaprojectionschema.cpp \
    ../engine/typedinputrouter.cpp \
    ../engine/workflowleases.cpp \
    ../engine/workflowmessages.cpp \
    ../engine/nativematcher.cpp \
    ../engine/responsejournal.cpp \
    ../engine/commandrouter.cpp \
    ../engine/resourceleases.cpp \
    ../engine/modulestatusregistry.cpp \
    ../engine/sessionstate.cpp \
    $$LUA_SOURCES

HEADERS += \
    ../gamedata/packagedgamedataruntime.h \
    ../gamedata/cachinggamedataservice.h \
    ../gamedata/sqlitegamedataservice.h \
    ../gamedata/spellpackformat.h \
    ../engine/gamedataservice.h \
    ../engine/eventsequence.h \
    ../engine/domainstate.h \
    ../engine/skillstateparser.h \
    ../engine/cooperativetasks.h \
    ../engine/luaexecutionguard.h \
    ../engine/configurationservice.h \
    ../engine/luaconfigurationmodule.h \
    ../engine/luagamedatamodule.h \
    ../engine/travelaction.h \
    ../engine/travelgraph.h \
    ../engine/luatravelmodule.h \
    ../engine/travelexecutor.h \
    ../engine/crossingprocedures.h \
    ../engine/travelsession.h \
    ../engine/roommarks.h \
    ../engine/luaengine.h \
    ../engine/luaprojectionschema.h \
    ../engine/typedinputrouter.h \
    ../engine/workflowleases.h \
    ../engine/workflowmessages.h \
    ../engine/workflowclient.h \
    ../engine/nativematcher.h \
    ../engine/responsejournal.h \
    ../engine/commandrouter.h \
    ../engine/resourceleases.h \
    ../engine/modulestatusregistry.h \
    ../engine/sessionstate.h

contains(QT, gui): error("Lua game-data harness must not link Qt Gui")
contains(QT, widgets): error("Lua game-data harness must not link Qt Widgets")
include(../engine/rapidyaml.pri)
