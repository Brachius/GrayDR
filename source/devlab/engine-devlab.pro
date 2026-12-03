QT += core network xml sql
CONFIG += qt warn_on depend_includepath console c++11
CONFIG -= app_bundle

TEMPLATE = app
TARGET = EngineDevLab

include(../engine/pcre2.pri)

INCLUDEPATH += $$PWD/../engine $$PWD/../gui $$PWD/../travelpack
LUA_SRC_DIR = $$clean_path($$PWD/../../../sources/lua-5.4.7/src)
INCLUDEPATH += $$LUA_SRC_DIR
LUA_SOURCES = $$files($$LUA_SRC_DIR/*.c)
LUA_SOURCES -= $$LUA_SRC_DIR/lua.c $$LUA_SRC_DIR/luac.c

win32:LIBS += -lpsapi -ldbghelp
win32:QMAKE_LFLAGS += -Wl,-Map,$$OUT_PWD/EngineDevLab.map

SOURCES += \
    main.cpp \
    ../travelpack/travelpackruntime.cpp \
    ../travelpack/travelpackbuilder.cpp \
    ../engine/captureproxy.cpp \
    ../engine/captureworkflow.cpp \
    ../engine/protocolreplay.cpp \
    ../engine/fixturemanifest.cpp \
    ../engine/eventsequence.cpp \
    ../engine/domainstate.cpp \
    ../engine/skillcatalogparser.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/headlessconnection.cpp \
    ../engine/commanddispatcher.cpp \
    ../engine/commandrouter.cpp \
    ../engine/resourceleases.cpp \
    ../engine/modulestatusregistry.cpp \
    ../engine/cooperativetasks.cpp \
    ../engine/scriptsupervisor.cpp \
    ../engine/supervisionstate.cpp \
    ../engine/enginesession.cpp \
    ../engine/luaexecutionguard.cpp \
    ../engine/configurationservice.cpp \
    ../engine/luaconfigurationmodule.cpp \
    ../engine/luagamedatamodule.cpp \
    ../engine/luaprofitmodule.cpp \
    ../engine/financialledgerstore.cpp \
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
    ../engine/gamedataservice.cpp \
    ../engine/workflowleases.cpp \
    ../engine/workflowmessages.cpp \
    ../engine/nativematcher.cpp \
    ../engine/responsejournal.cpp \
    ../engine/transportledger.cpp \
    ../engine/parsersignalbridge.cpp \
    ../engine/sessionstate.cpp \
    ../engine/userconfigurationschema.cpp \
    ../engine/userconfigurationservice.cpp \
    ../engine/userconfigurationstore.cpp \
    ../engine/mastertrainconfiguration.cpp \
    ../gui/xml/xmlparserthread.cpp \
    ../gui/gamedatacontainer.cpp \
    ../gui/textutils.cpp \
    $$LUA_SOURCES

HEADERS += \
    ../engine/protocolreplay.h \
    ../engine/captureproxy.h \
    ../engine/captureworkflow.h \
    ../engine/fixturemanifest.h \
    ../engine/eventsequence.h \
    ../engine/domainstate.h \
    ../engine/skillcatalogparser.h \
    ../engine/skillstateparser.h \
    ../engine/headlessconnection.h \
    ../engine/commanddispatcher.h \
    ../engine/commandrouter.h \
    ../engine/resourceleases.h \
    ../engine/modulestatusregistry.h \
    ../engine/cooperativetasks.h \
    ../engine/scriptsupervisor.h \
    ../engine/supervisionstate.h \
    ../engine/enginesession.h \
    ../engine/luaexecutionguard.h \
    ../engine/configurationservice.h \
    ../engine/luaconfigurationmodule.h \
    ../engine/luagamedatamodule.h \
    ../engine/luaprofitmodule.h \
    ../engine/financialledgerstore.h \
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
    ../engine/gamedataservice.h \
    ../engine/workflowleases.h \
    ../engine/workflowmessages.h \
    ../engine/workflowclient.h \
    ../engine/nativematcher.h \
    ../engine/responsejournal.h \
    ../engine/transportledger.h \
    ../engine/parsersignalbridge.h \
    ../engine/sessionstate.h \
    ../gui/xml/xmlparserthread.h \
    ../gui/gamedatacontainer.h \
    ../gui/textutils.h
include(../engine/rapidyaml.pri)
