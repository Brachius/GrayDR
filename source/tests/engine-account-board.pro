QT += testlib core gui widgets
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-account-board

INCLUDEPATH += $$PWD/../account-board

SOURCES += \
    tst_engine_account_board.cpp \
    ../account-board/logsnapshot.cpp \
    ../account-board/boardsettings.cpp \
    ../account-board/boardwindow.cpp

HEADERS += \
    ../account-board/logsnapshot.h \
    ../account-board/boardsettings.h \
    ../account-board/boardwindow.h
