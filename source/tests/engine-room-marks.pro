QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-room-marks

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_room_marks.cpp \
    ../engine/roommarks.cpp \
    ../engine/drawnmap.cpp \
    ../engine/travelgraph.cpp

HEADERS += \
    ../engine/roommarks.h \
    ../engine/drawnmap.h \
    ../engine/travelaction.h \
    ../engine/travelgraph.h

contains(QT, gui): error("Room marks harness must not link Qt Gui")
