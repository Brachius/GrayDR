QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-capture-workflow

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_capture_workflow.cpp \
    ../engine/captureworkflow.cpp \
    ../engine/protocolreplay.cpp \
    ../engine/fixturemanifest.cpp \
    ../engine/transportledger.cpp \
    ../engine/eventsequence.cpp

HEADERS += \
    ../engine/captureworkflow.h \
    ../engine/protocolreplay.h \
    ../engine/fixturemanifest.h \
    ../engine/transportledger.h \
    ../engine/eventsequence.h
