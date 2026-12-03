TEMPLATE = lib
TARGET = pcre2-16

CONFIG -= qt debug debug_and_release
CONFIG += staticlib release c99 warn_on

isEmpty(PCRE2_SOURCE_ROOT): error(PCRE2_SOURCE_ROOT was not provided)
isEmpty(PCRE2_GENERATED_ROOT): error(PCRE2_GENERATED_ROOT was not provided)
!exists($$PCRE2_SOURCE_ROOT/src/pcre2_internal.h): error(PCRE2 source root is invalid)
!exists($$PCRE2_GENERATED_ROOT/config.h): error(Generated PCRE2 config is missing)

DESTDIR = $$OUT_PWD/lib
OBJECTS_DIR = $$OUT_PWD/obj
INCLUDEPATH += $$PCRE2_GENERATED_ROOT $$PCRE2_SOURCE_ROOT/src
DEFINES += HAVE_CONFIG_H PCRE2_CODE_UNIT_WIDTH=16 PCRE2_STATIC

SOURCES += \
    $$PCRE2_SOURCE_ROOT/src/pcre2_auto_possess.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_chkdint.c \
    $$PCRE2_GENERATED_ROOT/pcre2_chartables.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_compile.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_compile_cgroup.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_compile_class.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_config.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_context.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_convert.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_dfa_match.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_error.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_extuni.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_find_bracket.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_jit_compile.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_maketables.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_match.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_match_data.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_match_next.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_newline.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_ord2utf.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_pattern_info.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_script_run.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_serialize.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_string_utils.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_study.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_substitute.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_substring.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_tables.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_ucd.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_valid_utf.c \
    $$PCRE2_SOURCE_ROOT/src/pcre2_xclass.c
