QT += testlib core network xml
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-workflow-lifecycle

INCLUDEPATH += $$PWD/../engine $$PWD/../gui

include($$PWD/../engine/engine.pri)

SOURCES += \
    tst_engine_workflow_lifecycle.cpp \
    ../gui/xml/xmlparserthread.cpp \
    ../gui/gamedatacontainer.cpp \
    ../gui/textutils.cpp

HEADERS += \
    ../gui/xml/xmlparserthread.h \
    ../gui/gamedatacontainer.h \
    ../gui/textutils.h
