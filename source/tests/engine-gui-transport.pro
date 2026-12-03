QT = core network widgets testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-gui-transport

INCLUDEPATH += $$PWD/../gui

SOURCES += \
    tst_engine_gui_transport.cpp \
    ../gui/responsepresentationqueue.cpp \
    ../gui/tcpclient.cpp \
    ../gui/eauthservice.cpp \
    ../gui/clientsettings.cpp

HEADERS += \
    ../gui/responsepresentationqueue.h \
    ../gui/tcpclient.h \
    ../gui/eauthservice.h \
    ../gui/clientsettings.h \
    ../gui/lich/lich.h
