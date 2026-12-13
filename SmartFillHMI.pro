QT += core gui widgets concurrent network

CONFIG += c++11 warn_on
TEMPLATE = app
TARGET = SmartFillHMI
VERSION = 0.7.2
DEFINES += SMARTFILL_VERSION=$$VERSION

INCLUDEPATH += $$PWD/src

SOURCES += \
    src/main.cpp \
    src/ModelParser.cpp \
    src/ModelParseExchange.cpp \
    src/MainWindow.cpp \
    src/DashboardWorkflow.cpp \
    src/BoardCanvas.cpp \
    src/WorkflowPages.cpp \
    src/FillReport.cpp

HEADERS += \
    src/BackgroundRead.h \
    src/ModelParser.h \
    src/ModelParseExchange.h \
    src/MainWindow.h \
    src/BoardCanvas.h \
    src/WorkflowPages.h \
    src/FillReport.h

RESOURCES += \
    resources.qrc

DESTDIR = $$PWD/bin
OBJECTS_DIR = $$PWD/build/obj
MOC_DIR = $$PWD/build/moc
RCC_DIR = $$PWD/build/rcc

win32-msvc* {
    QMAKE_CXXFLAGS += /utf-8
}
