#-------------------------------------------------
#
# Project created by QtCreator 2011-12-08T17:56:21
#
#-------------------------------------------------

RELEASE_VERSION = 0.1.8-engine-lab

DEFINES += RELEASE_VERSION=\\\"$$RELEASE_VERSION\\\"

!include(../common.pri) {
    error("Could not find the common.pri file!")
}

QT       += widgets core gui network xml sql

include(text/text.pri)
include(xml/xml.pri)
include(lich/lich.pri)
include(window/window.pri)
include(custom/custom.pri)
include(../engine/engine.pri)
include(toolbar/toolbar.pri)

# Travel pack composition for the primary session (2026-08-13): the
# shared graph loads from <application dir>/game-data, mirroring the
# headless host.
SOURCES += \
    ../travelpack/travelpackruntime.cpp \
    ../travelpack/travelpackbuilder.cpp \
    ../engine/travelresponsecatalog.cpp \
    ../gamedata/packagedgamedataruntime.cpp \
    ../gamedata/cachinggamedataservice.cpp \
    ../gamedata/sqlitegamedataservice.cpp
HEADERS += \
    ../travelpack/travelpackruntime.h \
    ../travelpack/travelpackbuilder.h \
    ../travelpack/travelpackformat.h \
    ../engine/travelresponsecatalog.h \
    ../gamedata/packagedgamedataruntime.h \
    ../gamedata/cachinggamedataservice.h \
    ../gamedata/sqlitegamedataservice.h \
    ../gamedata/spellpackformat.h
INCLUDEPATH += ../travelpack ../engine ../gamedata

APP_NAME = GrayDR

win32 {
    TARGET = $$APP_NAME
    DESTDIR = $$OUT_PWD
    LIBS += -ldwmapi
}

unix {
    TARGET = ../$$APP_NAME
}

TEMPLATE = app

SOURCES += main.cpp\
        mappicturewindow.cpp \
        mapcomposer.cpp \
        mapplacement.cpp \
        lnetclient.cpp \
        mainwindow.cpp \
    memtracker.cpp \
    clientsettings.cpp \
    roundtimedisplay.cpp \
    gamewindow.cpp \    
    commandline.cpp \
    keyboardfilter.cpp \
    copysource.cpp \
    menuhandler.cpp \
    eauthservice.cpp \
    gamedatacontainer.cpp \
    timerbar.cpp \
    wordcompleter.cpp \    
    appearancedialog.cpp \
    aboutdialog.cpp \
    connectwizard.cpp \
    securecredentialstore.cpp \
    wizardpage.cpp \
    genericwindowfactory.cpp \
    genericwindow.cpp \
    dockappearance.cpp \
    profileadddialog.cpp \
    generalsettings.cpp \
    snapshot.cpp \
    graydrstyle.cpp \
    graytitlebar.cpp \
    guiapplication.cpp \
    tray.cpp \
    tcpclient.cpp \
    windowfacade.cpp \
    textutils.cpp \
    shareddataservice.cpp \
    gridwindowfactory.cpp \
    gridwindow.cpp \
    windowwriterthread.cpp \
    gridwriterthread.cpp \
        genieutils.cpp \
    responsepresentationqueue.cpp \
    session.cpp \
    configurationstudio.cpp \
    configurationstudiomanager.cpp \
    luaconfigurationvalidator.cpp \
    observedguildstore.cpp \
    studiolayoutstore.cpp \
    enginelabwindow.cpp \
    sessionlaunchdialog.cpp \
    lablink.cpp \
    sessionprofilestore.cpp \
    gearstudiopage.cpp \
    mastertrainstudiopage.cpp \
    schemavalueeditor.cpp

HEADERS  += mainwindow.h \
    mappicturewindow.h \
    mapcomposer.h \
    mapplacement.h \
    lnetclient.h \
    clientsettings.h \
    navigationdefines.h \
    roundtimedisplay.h \
    gamewindow.h \
    commandline.h \
    version.h \
    keyboardfilter.h \
    copysource.h \
    menuhandler.h \
    eauthservice.h \
    gamedatacontainer.h \
    timerbar.h \
    defaultvalues.h \
    environment.h \
    wordcompleter.h \
    appearancedialog.h \
    aboutdialog.h \
    connectwizard.h \
    securecredentialstore.h \
    wizardpage.h \
    genericwindowfactory.h \
    genericwindow.h \
    dockappearance.h \
    profileadddialog.h \
    generalsettings.h \
    globaldefines.h \
    snapshot.h \
    windowinterface.h \
    graydrstyle.h \
    graytitlebar.h \
    guiapplication.h \
    tray.h \    
    tcpclient.h \
    windowfacade.h \
    ornateframecache.h \
    mainthreadprofiler.h \
    memtracker.h \
    textutils.h \
    shareddataservice.h \
    gridwindowfactory.h \
    gridwindow.h \
    windowwriterthread.h \
    gridwriterthread.h \
    gearrules.h \
    genieutils.h \
    concurrentqueue.h \
    workqueuethread.h \
    responsepresentationqueue.h \
    session.h \
    sharedtravelpack.h \
    configurationstudio.h \
    configurationstudiopage.h \
    configurationstudiomanager.h \
    luaconfigurationvalidator.h \
    observedguildstore.h \
    studiolayoutstore.h \
    enginelabwindow.h \
    sessionlaunchdialog.h \
    lablink.h \
    sessionprofilestore.h \
    gearstudiopage.h \
    mastertrainstudiopage.h \
    schemavalueeditor.h

FORMS    += mainwindow.ui \
    appearancedialog.ui \
    aboutdialog.ui \
    connectwizard.ui \
    profileadddialog.ui

RESOURCES += \
    toolbar.qrc \
    control.qrc \
    window.qrc

RC_FILE = resources.rc

win32:LIBS += -lcrypt32

OTHER_FILES += \
    resources.rc

# use relative path for libs in unix
unix:!mac{  
    QMAKE_LFLAGS += -rdynamic "-Wl,-rpath,\'\$$ORIGIN/lib\'"
}

ICON = images/shield.icns

#profile
#custom step: gcc -pg main.cpp -o profile_main

#debug flags
#CONFIG += DEBUG
#QMAKE_CXXFLAGS_DEBUG += -pg
#QMAKE_CXXFLAGS_MT_DBG += -pg
#QMAKE_LFLAGS_DEBUG += -pg

# automated release packaging
CONFIG(release, debug|release) {

    win32 {
        #QT 5.12.12
        # OpenSSL deployment - qt intallation specific, sensitive to build environment changes
        OPEN_SSL_DIR = $$shell_quote($$shell_path($$[QT_INSTALL_DATA]/../../Tools/QtCreator/bin))
        LIB_CRYPTO = $$shell_quote($$shell_path($$OPEN_SSL_DIR/libcrypto-1_1-x64.dll))
        LIB_SSL = $$shell_quote($$shell_path($$OPEN_SSL_DIR/libssl-1_1-x64.dll))

        DEPLOY_FILES = $$shell_quote($$shell_path($$PWD/../deploy/common))
        DEPLOY_FILES_WIN = $$shell_quote($$shell_path($$PWD/../deploy/win))
        RELEASE_PATH = $$shell_quote($$shell_path($$OUT_PWD/release/GrayDR-$$RELEASE_VERSION))
        PLUGINS_PATH = $$shell_quote($$shell_path($$RELEASE_PATH/plugins))
        # $${APP_NAME}.exe: unbraced $$APP_NAME.exe parses as a variable
        # literally named "APP_NAME.exe" (empty), which only worked by
        # accident under cmd's copy semantics.
        BIN = $$shell_quote($$shell_path($$OUT_PWD/$${APP_NAME}.exe))
        DEPLOY_QT = $$shell_quote($$shell_path($$[QT_INSTALL_BINS]/windeployqt))

        # Create the release directory first: the copy tool only auto-creates
        # it under cmd (xcopy); under an sh-flavored make shell it is cp and
        # fails on a missing parent, so this keeps the step shell-agnostic.
        postbuild.commands = $(MKDIR) $$RELEASE_PATH &
        postbuild.commands += $(COPY_DIR) $$DEPLOY_FILES $$RELEASE_PATH &
        postbuild.commands += $(COPY_DIR) $$DEPLOY_FILES_WIN $$RELEASE_PATH &
        postbuild.commands += $(COPY_FILE) $$LIB_CRYPTO $$RELEASE_PATH &
        postbuild.commands += $(COPY_FILE) $$LIB_SSL $$RELEASE_PATH

        DEPLOY = $(COPY_FILE) $$BIN $$RELEASE_PATH & $$DEPLOY_QT $$RELEASE_PATH --no-translations --no-webkit2 --no-opengl-sw --no-angle --plugindir $$PLUGINS_PATH
    }

    macx {
        #QT 5.12
        APP_PATH = ../GrayDR.app
        DEPLOY_FILES = $$shell_quote($$shell_path($$PWD/../deploy/common/))
        DEPLOY_FILES_MAC = $$shell_quote($$shell_path($$PWD/../deploy/mac/))
        BIN = $$shell_quote($$shell_path($$OUT_PWD/$$APP_PATH))
        DMG = $$shell_quote($$shell_path($$OUT_PWD/../GrayDR.dmg))
        RELEASE_FILE = $$shell_quote($$shell_path($$OUT_PWD/../graydr-osx.dmg))
        DEPLOY_PATH = $$shell_quote($$shell_path($$BIN/Contents/MacOS))
        DEPLOY_QT = $$shell_quote($$shell_path($$[QT_INSTALL_BINS]/macdeployqt))

        postbuild.commands = $(COPY_DIR) $$DEPLOY_FILES $$DEPLOY_PATH &&
        postbuild.commands += $(COPY_DIR) $$DEPLOY_FILES_MAC $$DEPLOY_PATH

        DEPLOY = $$DEPLOY_QT $$APP_PATH -dmg && $(COPY_FILE) $$DMG $$RELEASE_FILE
    }

    unix:!macx {
        # no deployer for linux; copy libs/plugins
        BIN = $$shell_quote($$shell_path($$OUT_PWD/../$$APP_NAME))
        DEPLOY_FILES = $$shell_quote($$shell_path($$PWD/../deploy/common/.))
        DEPLOY_FILES_LINUX = $$shell_quote($$shell_path($$PWD/../deploy/linux/.))
        RELEASE_DIR = GrayDR-$$RELEASE_VERSION
        RELEASE_PATH = $$shell_quote($$shell_path($$OUT_PWD/../release/$$RELEASE_DIR))
        QT_CONFIG_FILE = $$shell_quote($$shell_path($$OUT_PWD/../release/$$RELEASE_DIR/qt.conf))
        RELEASE_LIBRARIES = libQt5Widgets.so.5 libQt5Multimedia.so.5 libQt5Gui.so.5 libQt5Network.so.5 libQt5Xml.so.5 libQt5Core.so.5 \
                            libicui18n.so.66 llibicuuc.so.66 libicudata.so.66 libpng16.so.16

        # make release directory
        postbuild.commands = $$QMAKE_MKDIR $$RELEASE_PATH ;
        # copy deploy files
        postbuild.commands += $(COPY_DIR) $$DEPLOY_FILES $$RELEASE_PATH ;
        postbuild.commands += $(COPY_DIR) $$DEPLOY_FILES_LINUX $$RELEASE_PATH ;
        # copy compiled binary
        postbuild.commands += $(COPY_FILE) $$BIN $$RELEASE_PATH ;
        # qt.conf
        postbuild.commands += "echo '[Paths]\nPrefix=./\nLibraries=lib\nPlugins=plugins' > $$QT_CONFIG_FILE" ;
        # copy libraries
        postbuild.commands += $$QMAKE_MKDIR $$RELEASE_PATH/lib/ ;
        for(var, RELEASE_LIBRARIES) {
            postbuild.commands += $(COPY_FILE) -L $$[QT_INSTALL_LIBS]/$$var $$RELEASE_PATH/lib/ ;
        }
        # copy plugins
        postbuild.commands += $$QMAKE_MKDIR $$RELEASE_PATH/plugins/platforms/ ;
        postbuild.commands += $(COPY_FILE) -L $$[QT_INSTALL_PLUGINS]/platforms/libqxcb.so $$RELEASE_PATH/plugins/platforms/ ;

        postbuild.commands += $$QMAKE_MKDIR $$RELEASE_PATH/plugins/imageformats/ ;
        postbuild.commands += $(COPY_FILE) -L $$[QT_INSTALL_PLUGINS]/imageformats/*.so $$RELEASE_PATH/plugins/imageformats/ ;

        #compress package
        postbuild.commands += "tar -C $$RELEASE_PATH/../ -zcvf $$RELEASE_PATH/../graydr-debian64.tar.gz $$RELEASE_DIR"
    }

    QMAKE_EXTRA_TARGETS += prebuild
    PRE_TARGETDEPS = prebuild
    QMAKE_EXTRA_TARGETS += postbuild
    POST_TARGETDEPS += postbuild

    QMAKE_POST_LINK += $$DEPLOY
}
