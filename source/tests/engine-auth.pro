QT += testlib core network
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-auth

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_auth.cpp \
    ../engine/sessionauthenticator.cpp

HEADERS += \
    ../engine/sessionauthenticator.h
