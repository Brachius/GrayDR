QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-master-train

include(../engine/rapidyaml.pri)

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_master_train.cpp \
    ../engine/mastertrainconfiguration.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp

HEADERS += \
    ../engine/mastertrainconfiguration.h \
    ../engine/useryamladapter.h

contains(QT, gui): error("Master-train configuration harness must not link Qt Gui")
contains(QT, widgets): error("Master-train configuration harness must not link Qt Widgets")
