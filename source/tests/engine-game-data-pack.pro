QT = core sql testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-game-data-pack

INCLUDEPATH += $$PWD/../engine $$PWD/../gamedata

SOURCES += \
    tst_engine_game_data_pack.cpp \
    ../gamedata/spellpackbuilder.cpp \
    ../engine/datafilecache.cpp \
    ../engine/useryamladapter.cpp

HEADERS += \
    ../gamedata/spellpackbuilder.h \
    ../gamedata/spellpackformat.h \
    ../engine/useryamladapter.h

include(../engine/rapidyaml.pri)

contains(QT, gui): error("Game-data pack harness must not link Qt Gui")
contains(QT, widgets): error("Game-data pack harness must not link Qt Widgets")
!contains(QT, sql): error("Game-data pack harness requires Qt SQL")
