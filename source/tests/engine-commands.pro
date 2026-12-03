QT += testlib core
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-commands

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_commands.cpp \
    ../engine/commandrouter.cpp \
    ../engine/resourceleases.cpp \
    ../engine/modulestatusregistry.cpp \
    ../engine/sessionstate.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/typedinputrouter.cpp

HEADERS += \
    ../engine/commandrouter.h \
    ../engine/resourceleases.h \
    ../engine/modulestatusregistry.h \
    ../engine/sessionstate.h \
    ../engine/skillstateparser.h \
    ../engine/typedinputrouter.h
