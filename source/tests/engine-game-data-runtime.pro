QT = core sql testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-game-data-runtime

INCLUDEPATH += $$PWD/../engine $$PWD/../gamedata

SOURCES += \
    tst_engine_game_data_runtime.cpp \
    ../gamedata/packagedgamedataruntime.cpp \
    ../gamedata/cachinggamedataservice.cpp \
    ../gamedata/sqlitegamedataservice.cpp \
    ../gamedata/spellpackbuilder.cpp \
    ../engine/gamedataservice.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp

HEADERS += \
    ../gamedata/packagedgamedataruntime.h \
    ../gamedata/cachinggamedataservice.h \
    ../gamedata/sqlitegamedataservice.h \
    ../gamedata/spellpackbuilder.h \
    ../gamedata/spellpackformat.h \
    ../engine/gamedataservice.h \
    ../engine/useryamladapter.h

include(../engine/rapidyaml.pri)

contains(QT, gui): error("Packaged game-data runtime harness must not link Qt Gui")
contains(QT, widgets): error("Packaged game-data runtime harness must not link Qt Widgets")
!contains(QT, sql): error("Packaged game-data runtime harness requires Qt SQL")
