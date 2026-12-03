# Data Editor (2026-10-05): a standalone window for the hand-edited data
# files under <project>/data (spells, hunting zones, command answers, the
# Zasele keep list, crafting tools). It never talks to GrayDR; it reads and
# rewrites those files, keeping every line it did not change byte for byte.
QT += core gui widgets sql
CONFIG += qt warn_on depend_includepath c++11
CONFIG -= console

TEMPLATE = app
TARGET = DataEditor
DESTDIR = $$OUT_PWD

SOURCES += \
    main.cpp \
    editorwindow.cpp \
    datafiles.cpp \
    mapdata.cpp \
    mappage.cpp \
    yamldoc.cpp

HEADERS += \
    editorwindow.h \
    datafiles.h \
    mapdata.h \
    mappage.h \
    yamldoc.h
