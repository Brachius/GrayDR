QT = core sql testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-game-data-cache

INCLUDEPATH += $$PWD/../engine $$PWD/../gamedata

SOURCES += \
    tst_engine_game_data_cache.cpp \
    ../gamedata/cachinggamedataservice.cpp \
    ../gamedata/sqlitegamedataservice.cpp \
    ../engine/gamedataservice.cpp

HEADERS += \
    ../gamedata/cachinggamedataservice.h \
    ../gamedata/sqlitegamedataservice.h \
    ../gamedata/spellpackformat.h \
    ../engine/gamedataservice.h

win32:LIBS += -lpsapi

contains(QT, gui): error("Game-data cache harness must not link Qt Gui")
contains(QT, widgets): error("Game-data cache harness must not link Qt Widgets")
!contains(QT, sql): error("Game-data cache harness requires Qt SQL")
