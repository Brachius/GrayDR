QT = core testlib
QT -= gui
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-workflow-diagnostics

INCLUDEPATH += ../engine
HEADERS += \
    ../engine/workflowleases.h \
    ../engine/workflowmessages.h \
    ../engine/workflowstateprojection.h
SOURCES += \
    tst_engine_workflow_diagnostics.cpp \
    ../engine/workflowleases.cpp \
    ../engine/workflowmessages.cpp \
    ../engine/workflowstateprojection.cpp

contains(QT, gui): error("Workflow diagnostics must not link Qt Gui")
contains(QT, widgets): error("Workflow diagnostics must not link Qt Widgets")
