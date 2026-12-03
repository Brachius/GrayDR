QT = core sql
CONFIG += qt warn_on depend_includepath console c++11
CONFIG -= app_bundle

TEMPLATE = app
TARGET = EngineGameDataPackBuilder

INCLUDEPATH += $$PWD $$PWD/../engine

SOURCES += \
    main.cpp \
    spellpackbuilder.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp

HEADERS += \
    spellpackbuilder.h \
    spellpackformat.h \
    ../engine/useryamladapter.h

include(../engine/rapidyaml.pri)

contains(QT, gui): error("Game-data pack builder must not link Qt Gui")
contains(QT, widgets): error("Game-data pack builder must not link Qt Widgets")
!contains(QT, sql): error("Game-data pack builder requires Qt SQL")
