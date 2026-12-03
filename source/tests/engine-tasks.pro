QT = core testlib
QT -= gui
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-tasks

INCLUDEPATH += ../engine
SOURCES += \
    tst_engine_tasks.cpp \
    ../engine/cooperativetasks.cpp
HEADERS += ../engine/cooperativetasks.h

contains(QT, gui): error("Cooperative task harness must not link Qt Gui")
contains(QT, widgets): error("Cooperative task harness must not link Qt Widgets")
