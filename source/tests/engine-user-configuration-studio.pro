QT = core gui widgets testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-user-configuration-studio

INCLUDEPATH += $$PWD/../engine $$PWD/../gui
include(../engine/rapidyaml.pri)

SOURCES += \
    tst_engine_user_configuration_studio.cpp \
    ../engine/configurationservice.cpp \
    ../gui/clientsettings.cpp \
    ../gui/configurationstudio.cpp \
    ../gui/mastertrainstudiopage.cpp \
    ../gui/schemavalueeditor.cpp \
    ../gui/configurationstudiomanager.cpp \
    ../gui/observedguildstore.cpp \
    ../gui/studiolayoutstore.cpp \
    ../engine/userconfigurationschema.cpp \
    ../engine/userconfigurationservice.cpp \
    ../engine/userconfigurationstore.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp \
    ../engine/gearconfiguration.cpp \
    ../engine/mastertrainconfiguration.cpp

HEADERS += \
    ../gui/configurationstudio.h \
    ../gui/configurationstudiopage.h \
    ../gui/mastertrainstudiopage.h \
    ../gui/schemavalueeditor.h \
    ../gui/configurationstudiomanager.h \
    ../gui/observedguildstore.h \
    ../gui/studiolayoutstore.h \
    ../engine/userconfigurationschema.h \
    ../engine/userconfigurationservice.h \
    ../engine/configurationservice.h \
    ../engine/userconfigurationstore.h \
    ../engine/useryamladapter.h \
    ../engine/configurationprovider.h \
    ../engine/mastertrainconfiguration.h

contains(QT, sql): error("Configuration Studio must use the service, not Qt Sql")
