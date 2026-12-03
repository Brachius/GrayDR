QT = core sql testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-game-data-sqlite

INCLUDEPATH += $$PWD/../engine $$PWD/../gamedata

SOURCES += \
    tst_engine_game_data_sqlite.cpp \
    ../gamedata/sqlitegamedataservice.cpp \
    ../gamedata/spellpackbuilder.cpp \
    ../engine/gamedataservice.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp

HEADERS += \
    ../gamedata/sqlitegamedataservice.h \
    ../gamedata/spellpackbuilder.h \
    ../gamedata/spellpackformat.h \
    ../engine/gamedataservice.h \
    ../engine/useryamladapter.h

include(../engine/rapidyaml.pri)

contains(QT, gui): error("SQLite game-data harness must not link Qt Gui")
contains(QT, widgets): error("SQLite game-data harness must not link Qt Widgets")
!contains(QT, sql): error("SQLite game-data harness requires Qt SQL")
