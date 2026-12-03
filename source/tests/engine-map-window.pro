QT += testlib core gui widgets sql
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-map-window

INCLUDEPATH += $$PWD/../gui $$PWD/../engine $$PWD/../travelpack

SOURCES += \
    tst_engine_map_window.cpp \
    ../gui/mappicturewindow.cpp \
    ../gui/mapcomposer.cpp \
    ../gui/mapplacement.cpp \
    ../engine/roommarks.cpp \
    ../engine/drawnmap.cpp \
    ../engine/travelgraph.cpp \
    ../engine/travelexecutor.cpp \
    ../engine/crossingprocedures.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp \
    ../travelpack/travelpackruntime.cpp \
    ../travelpack/travelpackbuilder.cpp

HEADERS += \
    ../gui/mappicturewindow.h \
    ../gui/mapcomposer.h \
    ../gui/mapplacement.h \
    ../engine/roommarks.h \
    ../engine/drawnmap.h \
    ../engine/travelgraph.h \
    ../engine/travelexecutor.h \
    ../engine/crossingprocedures.h \
    ../travelpack/travelpackruntime.h \
    ../travelpack/travelpackbuilder.h \
    ../travelpack/travelpackformat.h

include(../engine/rapidyaml.pri)
