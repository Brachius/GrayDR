QT = core sql testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-travel-runtime

INCLUDEPATH += $$PWD/../engine $$PWD/../travelpack

SOURCES += \
    tst_engine_travel_runtime.cpp \
    ../travelpack/travelpackruntime.cpp \
    ../travelpack/travelpackbuilder.cpp \
    ../engine/travelgraph.cpp

HEADERS += \
    ../travelpack/travelpackruntime.h \
    ../travelpack/travelpackbuilder.h \
    ../travelpack/travelpackformat.h \
    ../engine/travelaction.h \
    ../engine/travelgraph.h

win32: LIBS += -lpsapi

contains(QT, gui): error("Travel runtime harness must not link Qt Gui")
contains(QT, widgets): error("Travel runtime harness must not link Qt Widgets")
!contains(QT, sql): error("Travel runtime harness requires Qt SQL")
