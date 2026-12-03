QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-user-configuration-service

INCLUDEPATH += $$PWD/../engine
include(../engine/rapidyaml.pri)

SOURCES += \
    tst_engine_user_configuration_service.cpp \
    ../engine/configurationservice.cpp \
    ../engine/userconfigurationservice.cpp \
    ../engine/userconfigurationstore.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp \
    ../engine/gearconfiguration.cpp \
    ../engine/mastertrainconfiguration.cpp \
    ../engine/userconfigurationschema.cpp

HEADERS += \
    ../engine/userconfigurationservice.h \
    ../engine/configurationservice.h \
    ../engine/userconfigurationstore.h \
    ../engine/useryamladapter.h \
    ../engine/configurationprovider.h \
    ../engine/gearconfiguration.h \
    ../engine/mastertrainconfiguration.h \
    ../engine/userconfigurationschema.h

contains(QT, gui): error("User configuration service must not link Qt Gui")
contains(QT, widgets): error("User configuration service must not link Qt Widgets")
contains(QT, sql): error("User settings must not depend on Qt Sql")
