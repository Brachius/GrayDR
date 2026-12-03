QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-configuration

INCLUDEPATH += $$PWD/../engine
SOURCES += \
    tst_engine_configuration.cpp \
    ../engine/configurationoverlay.cpp

HEADERS += \
    ../engine/configurationoverlay.h \
    ../engine/configurationprovider.h

contains(QT, gui): error("Configuration core must not link Qt Gui")
contains(QT, widgets): error("Configuration core must not link Qt Widgets")
