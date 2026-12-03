QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-travel-session

include(../engine/pcre2.pri)

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_travel_session.cpp \
    ../engine/travelsession.cpp \
    ../engine/roommarks.cpp \
    ../engine/travelexecutor.cpp \
    ../engine/crossingprocedures.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp \
    ../engine/travelgraph.cpp \
    ../engine/nativematcher.cpp \
    ../engine/responsejournal.cpp \
    ../engine/commandrouter.cpp \
    ../engine/resourceleases.cpp \
    ../engine/modulestatusregistry.cpp \
    ../engine/eventsequence.cpp \
    ../engine/sessionstate.cpp \
    ../engine/skillstateparser.cpp

HEADERS += \
    ../engine/travelsession.h \
    ../engine/roommarks.h \
    ../engine/sessionstate.h \
    ../engine/skillstateparser.h \
    ../engine/travelexecutor.h \
    ../engine/crossingprocedures.h \
    ../engine/travelgraph.h \
    ../engine/travelaction.h \
    ../engine/commandresponseowner.h \
    ../engine/nativematcher.h \
    ../engine/responsejournal.h \
    ../engine/commandrouter.h \
    ../engine/resourceleases.h \
    ../engine/modulestatusregistry.h \
    ../engine/eventsequence.h
include(../engine/rapidyaml.pri)
