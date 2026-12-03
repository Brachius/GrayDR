QT += testlib core
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-container

INCLUDEPATH += $$PWD/../gui

SOURCES += \
    tst_engine_container.cpp \
    ../gui/gamedatacontainer.cpp \
    ../gui/textutils.cpp

HEADERS += \
    ../gui/gamedatacontainer.h \
    ../gui/textutils.h
