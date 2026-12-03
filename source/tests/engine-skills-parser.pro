QT += testlib core xml
CONFIG += qt warn_on depend_includepath testcase

TEMPLATE = app
TARGET = engine-skills-parser

INCLUDEPATH += $$PWD/../engine $$PWD/../gui

SOURCES += \
    tst_engine_skills_parser.cpp \
    ../engine/domainstate.cpp \
    ../engine/skillstateparser.cpp \
    ../engine/sessionstate.cpp \
    ../engine/parsersignalbridge.cpp \
    ../gui/xml/xmlparserthread.cpp \
    ../gui/gamedatacontainer.cpp \
    ../gui/textutils.cpp

HEADERS += \
    ../engine/domainstate.h \
    ../engine/skillstateparser.h \
    ../engine/sessionstate.h \
    ../engine/parsersignalbridge.h \
    ../gui/xml/xmlparserthread.h \
    ../gui/gamedatacontainer.h \
    ../gui/textutils.h
