QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-workflow-leases

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_workflow_leases.cpp \
    ../engine/workflowleases.cpp

HEADERS += \
    ../engine/workflowleases.h
