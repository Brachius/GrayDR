QT += testlib core
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-pcre2-limits

include(../engine/pcre2.pri)

SOURCES += tst_engine_pcre2_limits.cpp
