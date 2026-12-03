include($$PWD/core.pri)

# GrayDR/parser, transport, authentication, and multi-character adapters.
# These are deliberately outside core.pri.
HEADERS += \
    $$PWD/parsersignalbridge.h \
    $$PWD/characterruntime.h \
    $$PWD/runtimecoordinator.h \
    $$PWD/runtimeadapter.h \
    $$PWD/headlessconnection.h \
    $$PWD/sessionauthenticator.h \
    $$PWD/runtimeworkflowclient.h

SOURCES += \
    $$PWD/parsersignalbridge.cpp \
    $$PWD/characterruntime.cpp \
    $$PWD/runtimecoordinator.cpp \
    $$PWD/runtimeadapter.cpp \
    $$PWD/headlessconnection.cpp \
    $$PWD/sessionauthenticator.cpp \
    $$PWD/runtimeworkflowclient.cpp
