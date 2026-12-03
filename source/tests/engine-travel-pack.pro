QT = core sql testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-travel-pack

INCLUDEPATH += $$PWD/../engine $$PWD/../travelpack

SOURCES += \
    tst_engine_travel_pack.cpp \
    ../travelpack/travelpackbuilder.cpp \
    ../engine/travelgraph.cpp

HEADERS += \
    ../travelpack/travelpackbuilder.h \
    ../travelpack/travelpackformat.h \
    ../engine/travelaction.h \
    ../engine/travelgraph.h

contains(QT, gui): error("Travel pack harness must not link Qt Gui")
contains(QT, widgets): error("Travel pack harness must not link Qt Widgets")
!contains(QT, sql): error("Travel pack harness requires Qt SQL")
