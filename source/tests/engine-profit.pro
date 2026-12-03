QT = core sql testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-profit

INCLUDEPATH += $$PWD/../engine

SOURCES += \
    tst_engine_profit.cpp \
    ../engine/financialledgerstore.cpp

HEADERS += ../engine/financialledgerstore.h

contains(QT, gui): error("Profit ledger harness must not link Qt Gui")
contains(QT, widgets): error("Profit ledger harness must not link Qt Widgets")
