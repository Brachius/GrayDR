QT += testlib core
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-dispatch

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_dispatch.cpp \
    ../engine/commanddispatcher.cpp \
    ../engine/commandrouter.cpp \
    ../engine/sessionstate.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/resourceleases.cpp

HEADERS += \
    ../engine/commanddispatcher.h \
    ../engine/commandrouter.h \
    ../engine/sessionstate.h \
    ../engine/skillstateparser.h \
    ../engine/resourceleases.h
