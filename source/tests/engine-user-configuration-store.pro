QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-user-configuration-store

INCLUDEPATH += $$PWD/../engine
include(../engine/rapidyaml.pri)

SOURCES += \
    tst_engine_user_configuration_store.cpp \
    ../engine/userconfigurationstore.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp

HEADERS += \
    ../engine/userconfigurationstore.h \
    ../engine/useryamladapter.h \
    ../engine/configurationprovider.h

contains(QT, gui): error("User configuration store must not link Qt Gui")
contains(QT, widgets): error("User configuration store must not link Qt Widgets")
contains(QT, sql): error("User settings must not depend on Qt Sql")
