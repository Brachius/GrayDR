QT += testlib core
QT -= gui
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-travel-responses

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_travel_responses.cpp \
    ../engine/travelresponsecatalog.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp

HEADERS += \
    ../engine/travelresponsecatalog.h \
    ../engine/useryamladapter.h

include(../engine/rapidyaml.pri)
