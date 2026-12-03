# Frontend-neutral engine core. Keep this list free of Qt Widgets/Gui,
# frontend source, game-protocol parsers, sockets, and Qt Network. Qt SQL is
# used only for the profile-local durable financial ledger.

QT += sql

include($$PWD/pcre2.pri)
include($$PWD/rapidyaml.pri)

HEADERS += \
    $$PWD/configurationservice.h \
    $$PWD/useryamladapter.h \
    $$PWD/userconfigurationstore.h \
    $$PWD/userconfigurationservice.h \
    $$PWD/userconfigurationschema.h \
    $$PWD/gearconfiguration.h \
    $$PWD/mastertrainconfiguration.h \
    $$PWD/geardetector.h \
    $$PWD/weaponskillparse.h \
    $$PWD/weaponskilldetector.h \
    $$PWD/financialledgerstore.h \
    $$PWD/scriptvarsstore.h \
    $$PWD/gamedataservice.h \
    $$PWD/configurationprovider.h \
    $$PWD/configurationoverlay.h \
    $$PWD/eventsequence.h \
    $$PWD/ingressprovenance.h \
    $$PWD/domainstate.h \
    $$PWD/luaprojectionschema.h \
    $$PWD/typedinputrouter.h \
    $$PWD/skillcatalogparser.h \
    $$PWD/skillstateparser.h \
    $$PWD/sessionstate.h \
    $$PWD/modulestatusregistry.h \
    $$PWD/resourceleases.h \
    $$PWD/workflowleases.h \
    $$PWD/workflowmessages.h \
    $$PWD/workflowstateprojection.h \
    $$PWD/workflowclient.h \
    $$PWD/workflowhub.h \
    $$PWD/cooperativetasks.h \
    $$PWD/scriptsupervisor.h \
    $$PWD/supervisionstate.h \
    $$PWD/commandrouter.h \
    $$PWD/commandresponseowner.h \
    $$PWD/luaexecutionguard.h \
    $$PWD/luaconfigurationmodule.h \
    $$PWD/luagamedatamodule.h \
    $$PWD/luaprofitmodule.h \
    $$PWD/travelaction.h \
    $$PWD/travelgraph.h \
    $$PWD/travelexecutor.h \
    $$PWD/crossingprocedures.h \
    $$PWD/travelsession.h \
    $$PWD/roommarks.h \
    $$PWD/drawnmap.h \
    $$PWD/luatravelmodule.h \
    $$PWD/luaengine.h \
    $$PWD/nativematcher.h \
    $$PWD/responsejournal.h \
    $$PWD/transportledger.h \
    $$PWD/sessionlogger.h \
    $$PWD/reconnectcontroller.h \
    $$PWD/journalsink.h \
    $$PWD/traveldebug.h \
    $$PWD/clockdebug.h \
    $$PWD/commanddispatcher.h \
    $$PWD/enginesession.h

SOURCES += \
    $$PWD/configurationservice.cpp \
    $$PWD/datafilecache.cpp \
    $$PWD/useryamladapter.cpp \
    $$PWD/userconfigurationstore.cpp \
    $$PWD/userconfigurationservice.cpp \
    $$PWD/userconfigurationschema.cpp \
    $$PWD/gearconfiguration.cpp \
    $$PWD/mastertrainconfiguration.cpp \
    $$PWD/geardetector.cpp \
    $$PWD/weaponskillparse.cpp \
    $$PWD/weaponskilldetector.cpp \
    $$PWD/financialledgerstore.cpp \
    $$PWD/scriptvarsstore.cpp \
    $$PWD/gamedataservice.cpp \
    $$PWD/configurationoverlay.cpp \
    $$PWD/eventsequence.cpp \
    $$PWD/domainstate.cpp \
    $$PWD/luaprojectionschema.cpp \
    $$PWD/typedinputrouter.cpp \
    $$PWD/skillcatalogparser.cpp \
    $$PWD/skillstateparser.cpp \
    $$PWD/sessionstate.cpp \
    $$PWD/modulestatusregistry.cpp \
    $$PWD/resourceleases.cpp \
    $$PWD/workflowleases.cpp \
    $$PWD/workflowmessages.cpp \
    $$PWD/workflowstateprojection.cpp \
    $$PWD/workflowhub.cpp \
    $$PWD/cooperativetasks.cpp \
    $$PWD/scriptsupervisor.cpp \
    $$PWD/supervisionstate.cpp \
    $$PWD/commandrouter.cpp \
    $$PWD/luaexecutionguard.cpp \
    $$PWD/luaconfigurationmodule.cpp \
    $$PWD/luagamedatamodule.cpp \
    $$PWD/luaprofitmodule.cpp \
    $$PWD/travelgraph.cpp \
    $$PWD/travelexecutor.cpp \
    $$PWD/crossingprocedures.cpp \
    $$PWD/travelsession.cpp \
    $$PWD/roommarks.cpp \
    $$PWD/drawnmap.cpp \
    $$PWD/luatravelmodule.cpp \
    $$PWD/luaengine.cpp \
    $$PWD/nativematcher.cpp \
    $$PWD/responsejournal.cpp \
    $$PWD/transportledger.cpp \
    $$PWD/sessionlogger.cpp \
    $$PWD/reconnectcontroller.cpp \
    $$PWD/commanddispatcher.cpp \
    $$PWD/enginesession.cpp

LUA_SRC_DIR = $$clean_path($$PWD/../../../sources/lua-5.4.7/src)
INCLUDEPATH += $$LUA_SRC_DIR
LUA_SOURCES = $$files($$LUA_SRC_DIR/*.c)
LUA_SOURCES -= $$LUA_SRC_DIR/lua.c $$LUA_SRC_DIR/luac.c
SOURCES += $$LUA_SOURCES
