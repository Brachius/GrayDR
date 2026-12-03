QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-workflow-handoff

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_workflow_handoff.cpp \
    ../engine/workflowleases.cpp

HEADERS += \
    ../engine/workflowleases.h
