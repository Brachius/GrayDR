QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-workflow-messages

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_workflow_messages.cpp \
    ../engine/workflowmessages.cpp \
    ../engine/workflowleases.cpp

HEADERS += \
    ../engine/workflowmessages.h \
    ../engine/workflowleases.h
