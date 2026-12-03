QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-user-yaml

INCLUDEPATH += $$PWD/../engine
include(../engine/rapidyaml.pri)

SOURCES += \
    tst_engine_user_yaml.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp

HEADERS += \
    ../engine/useryamladapter.h

contains(QT, gui): error("User YAML adapter must not link Qt Gui")
contains(QT, widgets): error("User YAML adapter must not link Qt Widgets")
contains(QT, sql): error("User YAML settings must not depend on Qt Sql")
