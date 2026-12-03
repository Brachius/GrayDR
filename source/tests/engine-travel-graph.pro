QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-travel-graph

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_travel_graph.cpp \
    ../engine/travelgraph.cpp

HEADERS += \
    ../engine/travelgraph.h \
    ../engine/travelaction.h
