QT += core gui widgets concurrent network

CONFIG += c++17 warn_on
TEMPLATE = app
TARGET = SmartFillHMI
VERSION = 0.11.1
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
    src/CamPlan.cpp \
    src/CamPlanImport.cpp \
    src/TcpDataClient.cpp \
    src/FillSimulationClient.cpp \
    src/TcpIntegrationUi.cpp \
    src/FillReport.cpp

HEADERS += \
    src/TrialLog.h \
    src/BackgroundRead.h \
    src/ModelParser.h \
    src/ModelParseExchange.h \
    src/MainWindow.h \
    src/BoardCanvas.h \
    src/WorkflowPages.h \
    src/CamPlan.h \
    src/EthernetProtocol.h \
    src/TcpDataClient.h \
    src/FillSimulationClient.h \
    src/FillReport.h

RESOURCES += \
    resources.qrc

DISTFILES += README.md MODEL_INTERFACE.md RESULT_INTERFACE.md

# Copy the Windows model parser beside the executable in a shadow build.
win32 {
    CAM_SOURCE = $$clean_path($$PWD/bin/modules/model-parser)
    CAM_OUTPUT = $$clean_path($$OUT_PWD/bin/modules/model-parser)
    !equals(CAM_SOURCE, $$CAM_OUTPUT):exists($$CAM_SOURCE) {
        CAM_SOURCE_REL = $$relative_path($$CAM_SOURCE, $$OUT_PWD)
        CAM_OUTPUT_REL = $$relative_path($$CAM_OUTPUT, $$OUT_PWD)
        QMAKE_POST_LINK += $$QMAKE_COPY_DIR $$shell_quote($$shell_path($$CAM_SOURCE_REL)) $$shell_quote($$shell_path($$CAM_OUTPUT_REL))
    }
}

# Linux uses the same bin-linux layout as the verified Kylin CAM adapter.
# The resolver reads the supplied Windows CAM program from the sibling bin.
win32: DESTDIR = bin
unix: DESTDIR = $$PWD/bin-linux
OBJECTS_DIR = build/obj
MOC_DIR = build/moc
RCC_DIR = build/rcc

win32-msvc* {
    QMAKE_CXXFLAGS += /utf-8
}
