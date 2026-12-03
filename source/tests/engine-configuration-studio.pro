QT = core gui widgets testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-configuration-studio

INCLUDEPATH += $$PWD/../engine $$PWD/../gui

SOURCES += \
    tst_engine_configuration_studio.cpp \
    ../engine/configurationservice.cpp \
    ../gui/configurationstudio.cpp \
    ../gui/observedguildstore.cpp \
    ../gui/studiolayoutstore.cpp \
    ../gui/clientsettings.cpp \
    ../gui/schemavalueeditor.cpp

HEADERS += \
    ../engine/configurationservice.h \
    ../gui/configurationstudio.h \
    ../gui/observedguildstore.h \
    ../gui/studiolayoutstore.h \
    ../gui/clientsettings.h \
    ../gui/schemavalueeditor.h

contains(QT, sql): error("Configuration Studio must use the service, not Qt Sql")
