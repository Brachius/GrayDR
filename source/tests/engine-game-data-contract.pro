QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-game-data-contract

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_game_data_contract.cpp \
    ../engine/gamedataservice.cpp

HEADERS += \
    ../engine/gamedataservice.h

contains(QT, gui): error("Game-data contract must not link Qt Gui")
contains(QT, widgets): error("Game-data contract must not link Qt Widgets")
contains(QT, sql): error("Game-data contract must not expose its SQLite adapter")
