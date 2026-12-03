QT = core testlib
QT -= gui
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-task-examples

INCLUDEPATH += ../engine
SOURCES += tst_engine_task_examples.cpp

include(../engine/core.pri)

contains(QT, gui): error("Task example tests must not link Qt Gui")
contains(QT, widgets): error("Task example tests must not link Qt Widgets")
