QT += testlib core network xml gui
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-state-projection-safety

include(../engine/engine.pri)

INCLUDEPATH += $$PWD/../engine $$PWD/../gui

SOURCES += \
    tst_engine_state_projection_safety.cpp \
    ../engine/enginecontrolserver.cpp \
    ../gui/xml/xmlparserthread.cpp \
    ../gui/gamedatacontainer.cpp \
    ../gui/textutils.cpp

HEADERS += \
    ../engine/enginecontrolserver.h \
    ../gui/xml/xmlparserthread.h \
    ../gui/gamedatacontainer.h \
    ../gui/textutils.h

win32:LIBS += -lpsapi
