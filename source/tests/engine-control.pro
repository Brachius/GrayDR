QT += testlib core network xml gui
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-control

include(../engine/pcre2.pri)
QT += sql
SOURCES += ../engine/financialledgerstore.cpp ../engine/luaprofitmodule.cpp
HEADERS += ../engine/financialledgerstore.h ../engine/luaprofitmodule.h

INCLUDEPATH += $$PWD/../engine $$PWD/../gui
LUA_SRC_DIR = $$clean_path($$PWD/../../../sources/lua-5.4.7/src)
INCLUDEPATH += $$LUA_SRC_DIR
LUA_SOURCES = $$files($$LUA_SRC_DIR/*.c)
LUA_SOURCES -= $$LUA_SRC_DIR/lua.c $$LUA_SRC_DIR/luac.c

SOURCES += \
    tst_engine_control.cpp \
    ../engine/eventsequence.cpp \
    ../engine/domainstate.cpp \
    ../engine/skillcatalogparser.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/enginecontrolserver.cpp \
    ../engine/characterruntime.cpp \
    ../engine/headlessconnection.cpp \
    ../engine/runtimecoordinator.cpp \
    ../engine/runtimeworkflowclient.cpp \
    ../engine/workflowleases.cpp \
    ../engine/workflowmessages.cpp \
    ../engine/workflowstateprojection.cpp \
    ../engine/runtimeadapter.cpp \
    ../engine/sessionauthenticator.cpp \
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
    ../engine/travelgraph.cpp \
    ../engine/luatravelmodule.cpp \
    ../engine/travelexecutor.cpp \
    ../engine/crossingprocedures.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp \
    ../engine/userconfigurationstore.cpp \
    ../engine/userconfigurationservice.cpp \
    ../engine/userconfigurationschema.cpp \
    ../engine/mastertrainconfiguration.cpp \
    ../engine/travelsession.cpp \
    ../engine/roommarks.cpp \
    ../engine/luaengine.cpp \
    ../engine/gearconfiguration.cpp \
    ../engine/geardetector.cpp \
    ../engine/scriptvarsstore.cpp \
    ../engine/luaprojectionschema.cpp \
    ../engine/typedinputrouter.cpp \
    ../engine/gamedataservice.cpp \
    ../engine/nativematcher.cpp \
    ../engine/responsejournal.cpp \
    ../engine/transportledger.cpp \
    ../engine/sessionstate.cpp \
    ../engine/parsersignalbridge.cpp \
    ../gui/xml/xmlparserthread.cpp \
    ../gui/gamedatacontainer.cpp \
    ../gui/textutils.cpp \
    $$LUA_SOURCES

HEADERS += \
    ../engine/eventsequence.h \
    ../engine/domainstate.h \
    ../engine/skillcatalogparser.h \
    ../engine/skillstateparser.h \
    ../engine/enginecontrolserver.h \
    ../engine/characterruntime.h \
    ../engine/headlessconnection.h \
    ../engine/runtimecoordinator.h \
    ../engine/runtimeworkflowclient.h \
    ../engine/workflowclient.h \
    ../engine/workflowleases.h \
    ../engine/workflowmessages.h \
    ../engine/workflowstateprojection.h \
    ../engine/runtimeadapter.h \
    ../engine/sessionauthenticator.h \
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
    ../engine/travelaction.h \
    ../engine/travelgraph.h \
    ../engine/luatravelmodule.h \
    ../engine/travelexecutor.h \
    ../engine/crossingprocedures.h \
    ../engine/useryamladapter.h \
    ../engine/userconfigurationstore.h \
    ../engine/userconfigurationservice.h \
    ../engine/userconfigurationschema.h \
    ../engine/mastertrainconfiguration.h \
    ../engine/travelsession.h \
    ../engine/roommarks.h \
    ../engine/luaengine.h \
    ../engine/gearconfiguration.h \
    ../engine/geardetector.h \
    ../engine/luaprojectionschema.h \
    ../engine/typedinputrouter.h \
    ../engine/gamedataservice.h \
    ../engine/nativematcher.h \
    ../engine/responsejournal.h \
    ../engine/transportledger.h \
    ../engine/sessionstate.h \
    ../engine/parsersignalbridge.h \
    ../gui/xml/xmlparserthread.h \
    ../gui/gamedatacontainer.h \
    ../gui/textutils.h
include(../engine/rapidyaml.pri)
