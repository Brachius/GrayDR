TEMPLATE = lib
TARGET = rapidyaml

CONFIG -= qt debug debug_and_release
CONFIG += staticlib release c++11 warn_on

isEmpty(RYML_SOURCE_ROOT): error(RYML_SOURCE_ROOT was not provided)
!exists($$RYML_SOURCE_ROOT/src/ryml.hpp): error(Rapid YAML source root is invalid)
!exists($$RYML_SOURCE_ROOT/ext/c4core.src/c4/substr.hpp): error(Rapid YAML c4core source is missing)

DESTDIR = $$OUT_PWD/lib
OBJECTS_DIR = $$OUT_PWD/obj
INCLUDEPATH += $$RYML_SOURCE_ROOT/src $$RYML_SOURCE_ROOT/ext/c4core.src

SOURCES += \
    $$RYML_SOURCE_ROOT/src/c4/yml/common.cpp \
    $$RYML_SOURCE_ROOT/src/c4/yml/emit_buf.cpp \
    $$RYML_SOURCE_ROOT/src/c4/yml/emit_file.cpp \
    $$RYML_SOURCE_ROOT/src/c4/yml/node_type.cpp \
    $$RYML_SOURCE_ROOT/src/c4/yml/parse.cpp \
    $$RYML_SOURCE_ROOT/src/c4/yml/reference_resolver.cpp \
    $$RYML_SOURCE_ROOT/src/c4/yml/scalar_style.cpp \
    $$RYML_SOURCE_ROOT/src/c4/yml/tag.cpp \
    $$RYML_SOURCE_ROOT/src/c4/yml/tree.cpp \
    $$RYML_SOURCE_ROOT/src/c4/yml/version.cpp \
    $$RYML_SOURCE_ROOT/ext/c4core.src/c4/base64.cpp \
    $$RYML_SOURCE_ROOT/ext/c4core.src/c4/error.cpp \
    $$RYML_SOURCE_ROOT/ext/c4core.src/c4/format.cpp \
    $$RYML_SOURCE_ROOT/ext/c4core.src/c4/language.cpp \
    $$RYML_SOURCE_ROOT/ext/c4core.src/c4/memory_util.cpp \
    $$RYML_SOURCE_ROOT/ext/c4core.src/c4/utf.cpp \
    $$RYML_SOURCE_ROOT/ext/c4core.src/c4/version.cpp
