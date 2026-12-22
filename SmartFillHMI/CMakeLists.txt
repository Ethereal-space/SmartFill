cmake_minimum_required(VERSION 3.16)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(SmartFillHMI LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_AUTOMOC ON)
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Concurrent Network)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Concurrent Network)
endif()
add_library(smartfill_ui STATIC
    src/MainWindow.cpp src/MainWindow.h src/DashboardWorkflow.cpp
    src/ModelParser.cpp src/ModelParseExchange.cpp
    src/CamPlan.cpp src/CamPlanImport.cpp src/BoardCanvas.cpp src/BoardCanvas.h
    src/WorkflowPages.cpp src/WorkflowPages.h src/FillReport.cpp src/FillReport.h
    src/TcpDataClient.cpp src/TcpDataClient.h
    src/FillSimulationClient.cpp src/FillSimulationClient.h src/TcpIntegrationUi.cpp
)
target_include_directories(smartfill_ui PUBLIC src)
target_link_libraries(smartfill_ui PUBLIC Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Concurrent Qt${QT_VERSION_MAJOR}::Network)
if(MSVC)
    target_compile_options(smartfill_ui PUBLIC /utf-8)
endif()
add_executable(SmartFillHMI WIN32 src/main.cpp)
target_compile_definitions(SmartFillHMI PRIVATE SMARTFILL_VERSION=0.11.1)
target_link_libraries(SmartFillHMI PRIVATE smartfill_ui)
if(UNIX AND NOT APPLE)
    # Match the source-relative layout used by the working Kylin qmake project.
    set_target_properties(SmartFillHMI PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin-linux")
endif()

# Keep the supplied Windows CAM module alongside binaries from a CMake build.
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bin/modules/model-parser")
    add_custom_command(TARGET SmartFillHMI POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/bin/modules/model-parser"
        "$<TARGET_FILE_DIR:SmartFillHMI>/modules/model-parser"
        VERBATIM)
endif()
