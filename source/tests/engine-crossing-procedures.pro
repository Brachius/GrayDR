QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-crossing-procedures

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_crossing_procedures.cpp \
    ../engine/crossingprocedures.cpp \
    ../engine/travelgraph.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp

HEADERS += \
    ../engine/crossingprocedures.h \
    ../engine/travelgraph.h \
    ../engine/travelresponsecatalog.h \
    ../engine/useryamladapter.h

include(../engine/rapidyaml.pri)
