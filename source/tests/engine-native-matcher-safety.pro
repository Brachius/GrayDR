QT += testlib core
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-native-matcher-safety

include(../engine/pcre2.pri)

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_native_matcher_safety.cpp \
    ../engine/nativematcher.cpp

HEADERS += \
    ../engine/nativematcher.h \
    ../engine/qtruntimesafety.h
