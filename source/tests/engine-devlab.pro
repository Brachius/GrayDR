QT += testlib core network xml
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-devlab

INCLUDEPATH += $$PWD/../engine $$PWD/../gui

SOURCES += \
    tst_engine_devlab.cpp \
    ../engine/captureproxy.cpp \
    ../engine/protocolreplay.cpp \
    ../engine/fixturemanifest.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/sessionstate.cpp \
    ../engine/parsersignalbridge.cpp \
    ../gui/xml/xmlparserthread.cpp \
    ../gui/gamedatacontainer.cpp \
    ../gui/textutils.cpp

HEADERS += \
    ../engine/protocolreplay.h \
    ../engine/captureproxy.h \
    ../engine/fixturemanifest.h \
    ../engine/skillstateparser.h \
    ../engine/sessionstate.h \
    ../engine/parsersignalbridge.h \
    ../gui/xml/xmlparserthread.h \
    ../gui/gamedatacontainer.h \
    ../gui/textutils.h
