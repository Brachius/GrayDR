QT += core testlib
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-transport

include(../engine/pcre2.pri)

SOURCES += \
    tst_engine_transport.cpp \
    ../engine/eventsequence.cpp \
    ../engine/nativematcher.cpp \
    ../engine/responsejournal.cpp \
    ../engine/transportledger.cpp

HEADERS += \
    ../engine/eventsequence.h \
    ../engine/nativematcher.h \
    ../engine/responsejournal.h \
    ../engine/transportledger.h

INCLUDEPATH += ../engine
