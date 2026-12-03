QT = core sql
CONFIG += qt warn_on depend_includepath console c++11
CONFIG -= app_bundle

TEMPLATE = app
TARGET = EngineMapPackBuilder

INCLUDEPATH += $$PWD $$PWD/../engine

SOURCES += \
    main.cpp \
    travelpackbuilder.cpp

HEADERS += \
    travelpackbuilder.h \
    travelpackformat.h \
    ../engine/travelaction.h \
    ../engine/travelgraph.h

SOURCES += \
    ../engine/travelgraph.cpp

contains(QT, gui): error("Travel pack builder must not link Qt Gui")
contains(QT, widgets): error("Travel pack builder must not link Qt Widgets")
!contains(QT, sql): error("Travel pack builder requires Qt SQL")
