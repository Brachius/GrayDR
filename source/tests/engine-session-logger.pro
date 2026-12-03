QT += core testlib
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-session-logger

SOURCES += \
    tst_engine_session_logger.cpp \
    ../engine/sessionlogger.cpp

HEADERS += ../engine/sessionlogger.h

INCLUDEPATH += ../engine
