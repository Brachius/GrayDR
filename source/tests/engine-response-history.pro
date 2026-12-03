QT += core testlib
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-response-history

include(../engine/pcre2.pri)

SOURCES += \
    tst_engine_response_history.cpp \
    ../engine/eventsequence.cpp \
    ../engine/nativematcher.cpp \
    ../engine/responsejournal.cpp

HEADERS += \
    ../engine/eventsequence.h \
    ../engine/nativematcher.h \
    ../engine/responsejournal.h

INCLUDEPATH += ../engine
