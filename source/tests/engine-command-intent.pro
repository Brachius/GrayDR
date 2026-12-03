QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-command-intent

INCLUDEPATH += $$PWD/../engine
SOURCES += \
    tst_engine_command_intent.cpp \
    ../engine/commandrouter.cpp \
    ../engine/sessionstate.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/resourceleases.cpp
HEADERS += \
    ../engine/commandrouter.h \
    ../engine/sessionstate.h \
    ../engine/skillstateparser.h \
    ../engine/resourceleases.h
