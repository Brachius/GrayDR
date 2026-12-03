QT = core testlib
QT -= gui
CONFIG += console testcase c++11
CONFIG -= app_bundle
TEMPLATE = app
TARGET = engine-supervision

INCLUDEPATH += ../engine
SOURCES += tst_engine_supervision.cpp

include(../engine/core.pri)

contains(QT, gui): error("Supervision core must not link Qt Gui")
contains(QT, widgets): error("Supervision core must not link Qt Widgets")
