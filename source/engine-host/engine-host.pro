QT += core network xml sql
CONFIG += console c++11 warn_on

TEMPLATE = app
TARGET = EngineHost
DESTDIR = $$OUT_PWD

include(../engine/pcre2.pri)
include(../engine/rapidyaml.pri)

INCLUDEPATH += $$PWD/../engine $$PWD/../gamedata $$PWD/../gui

LUA_SRC_DIR = $$clean_path($$PWD/../../../sources/lua-5.4.7/src)
INCLUDEPATH += $$LUA_SRC_DIR
LUA_SOURCES = $$files($$LUA_SRC_DIR/*.c)
LUA_SOURCES -= $$LUA_SRC_DIR/lua.c $$LUA_SRC_DIR/luac.c

SOURCES += \
    main.cpp \
    ../engine/configurationservice.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp \
    ../engine/travelresponsecatalog.cpp \
    ../engine/userconfigurationstore.cpp \
    ../engine/userconfigurationservice.cpp \
    ../engine/userconfigurationschema.cpp \
    ../engine/mastertrainconfiguration.cpp \
    ../engine/gearconfiguration.cpp \
    ../engine/geardetector.cpp \
    ../engine/financialledgerstore.cpp \
    ../engine/scriptvarsstore.cpp \
    ../engine/eventsequence.cpp \
    ../engine/captureworkflow.cpp \
    ../engine/protocolreplay.cpp \
    ../engine/fixturemanifest.cpp \
    ../engine/domainstate.cpp \
    ../engine/skillcatalogparser.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/sessionstate.cpp \
    ../engine/enginecontrolserver.cpp \
    ../engine/parsersignalbridge.cpp \
    ../engine/commandrouter.cpp \
    ../engine/resourceleases.cpp \
    ../engine/modulestatusregistry.cpp \
    ../engine/cooperativetasks.cpp \
    ../engine/scriptsupervisor.cpp \
    ../engine/supervisionstate.cpp \
    ../engine/commanddispatcher.cpp \
    ../engine/enginesession.cpp \
    ../engine/luaexecutionguard.cpp \
    ../engine/luaconfigurationmodule.cpp \
    ../engine/luagamedatamodule.cpp \
    ../engine/luaprofitmodule.cpp \
    ../engine/travelgraph.cpp \
    ../engine/luatravelmodule.cpp \
    ../engine/travelexecutor.cpp \
    ../engine/crossingprocedures.cpp \
    ../engine/travelsession.cpp \
    ../engine/roommarks.cpp \
    ../engine/luaengine.cpp \
    ../engine/luaprojectionschema.cpp \
    ../engine/typedinputrouter.cpp \
    ../engine/nativematcher.cpp \
    ../engine/responsejournal.cpp \
    ../engine/transportledger.cpp \
    ../engine/characterruntime.cpp \
    ../engine/runtimecoordinator.cpp \
    ../engine/runtimeworkflowclient.cpp \
    ../engine/runtimeadapter.cpp \
    ../engine/workflowleases.cpp \
    ../engine/workflowmessages.cpp \
    ../engine/workflowstateprojection.cpp \
    ../engine/headlessconnection.cpp \
    ../engine/sessionauthenticator.cpp \
    ../gamedata/packagedgamedataruntime.cpp \
    ../travelpack/travelpackruntime.cpp \
    ../travelpack/travelpackbuilder.cpp \
    ../gamedata/cachinggamedataservice.cpp \
    ../gamedata/sqlitegamedataservice.cpp \
    ../engine/gamedataservice.cpp \
    ../gui/xml/xmlparserthread.cpp \
    ../gui/gamedatacontainer.cpp \
    ../gui/textutils.cpp \
    ../gui/securecredentialstore.cpp \
    $$LUA_SOURCES

HEADERS += \
    ../engine/configurationservice.h \
    ../engine/useryamladapter.h \
    ../engine/travelresponsecatalog.h \
    ../engine/userconfigurationstore.h \
    ../engine/userconfigurationservice.h \
    ../engine/userconfigurationschema.h \
    ../engine/mastertrainconfiguration.h \
    ../engine/gearconfiguration.h \
    ../engine/geardetector.h \
    ../engine/financialledgerstore.h \
    ../engine/eventsequence.h \
    ../engine/captureworkflow.h \
    ../engine/protocolreplay.h \
    ../engine/fixturemanifest.h \
    ../engine/domainstate.h \
    ../engine/skillcatalogparser.h \
    ../engine/skillstateparser.h \
    ../engine/sessionstate.h \
    ../engine/enginecontrolserver.h \
    ../engine/parsersignalbridge.h \
    ../engine/commandrouter.h \
    ../engine/resourceleases.h \
    ../engine/modulestatusregistry.h \
    ../engine/cooperativetasks.h \
    ../engine/scriptsupervisor.h \
    ../engine/supervisionstate.h \
    ../engine/commanddispatcher.h \
    ../engine/enginesession.h \
    ../engine/luaexecutionguard.h \
    ../engine/luaconfigurationmodule.h \
    ../engine/luagamedatamodule.h \
    ../engine/luaprofitmodule.h \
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
    ../engine/nativematcher.h \
    ../engine/responsejournal.h \
    ../engine/transportledger.h \
    ../engine/characterruntime.h \
    ../engine/runtimecoordinator.h \
    ../engine/runtimeworkflowclient.h \
    ../engine/workflowclient.h \
    ../engine/runtimeadapter.h \
    ../engine/workflowleases.h \
    ../engine/workflowmessages.h \
    ../engine/workflowstateprojection.h \
    ../engine/headlessconnection.h \
    ../engine/sessionauthenticator.h \
    ../gamedata/packagedgamedataruntime.h \
    ../travelpack/travelpackruntime.h \
    ../travelpack/travelpackbuilder.h \
    ../travelpack/travelpackformat.h \
    ../gamedata/cachinggamedataservice.h \
    ../gamedata/sqlitegamedataservice.h \
    ../gamedata/spellpackformat.h \
    ../engine/gamedataservice.h \
    ../gui/xml/xmlparserthread.h \
    ../gui/gamedatacontainer.h \
    ../gui/textutils.h \
    ../gui/securecredentialstore.h

win32:LIBS += -lcrypt32
