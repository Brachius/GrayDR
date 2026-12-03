QT = core testlib
CONFIG += qt warn_on depend_includepath testcase c++11

TEMPLATE = app
TARGET = engine-boundary

INCLUDEPATH += $$PWD/../engine
SOURCES += tst_engine_boundary.cpp

include(../engine/core.pri)

contains(QT, gui): error("Engine core boundary must not link Qt Gui")
contains(QT, widgets): error("Engine core boundary must not link Qt Widgets")
for(core_source, SOURCES) {
    contains(core_source, .*/gui/.*): error("Engine core boundary includes a gui source: $$core_source")
}
for(core_header, HEADERS) {
    contains(core_header, .*/gui/.*): error("Engine core boundary includes a gui header: $$core_header")
}
