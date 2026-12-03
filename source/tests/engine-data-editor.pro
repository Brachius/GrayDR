QT += testlib core gui widgets sql
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-data-editor

INCLUDEPATH += $$PWD/../data-editor

SOURCES += \
    tst_engine_data_editor.cpp \
    ../data-editor/yamldoc.cpp \
    ../data-editor/datafiles.cpp \
    ../data-editor/mapdata.cpp \
    ../data-editor/mappage.cpp \
    ../data-editor/editorwindow.cpp

HEADERS += \
    ../data-editor/yamldoc.h \
    ../data-editor/datafiles.h \
    ../data-editor/mapdata.h \
    ../data-editor/mappage.h \
    ../data-editor/editorwindow.h
