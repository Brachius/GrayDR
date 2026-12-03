QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-travel-executor

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_travel_executor.cpp \
    ../engine/travelexecutor.cpp \
    ../engine/crossingprocedures.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp \
    ../engine/travelgraph.cpp

HEADERS += \
    ../engine/travelexecutor.h \
    ../engine/crossingprocedures.h \
    ../engine/travelgraph.h \
    ../engine/travelaction.h
include(../engine/rapidyaml.pri)
