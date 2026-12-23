cmake_minimum_required(VERSION 3.12)
project(EZ4Connect VERSION 1.3.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

option(NIGHTLY_BUILD    "Set if built nightly.")

if(NIGHTLY_BUILD)
    set(PROJ_VER "${GIT_HASH}-nightly")
elseif(DEFINED REL_VER)
    set(PROJ_VER "${REL_VER}")
else()
    set(PROJ_VER "${PROJECT_VERSION}-dev")
endif()

add_compile_definitions(PROJ_VER="${PROJ_VER}")
message("PROJ_VER=${PROJ_VER}")

find_package(Qt6 6.5 COMPONENTS
    Core
    Concurrent
    Gui
    Widgets
    Network
    Svg
    Core5Compat
    WebEngineWidgets
    REQUIRED
)


set(SOURCE_FILES
    main.cpp
    presentation/main/mainwindow.cpp
    presentation/main/mainwindowprofiles.cpp
    presentation/coordinators/traycontroller.cpp
    presentation/coordinators/profilemenucontroller.cpp
    presentation/coordinators/updatecoordinator.cpp
    infrastructure/platform/networkmonitor.cpp
    presentation/main/mainwindowcoordinator.cpp
    presentation/coordinators/authdialogcoordinator.cpp
    presentation/coordinators/connectionuicontroller.cpp
    application/applicationlogger.cpp
    application/commandlineoptions.cpp
    application/coreprocess.h
    application/connectionsession.cpp
    application/profileservice.cpp
    application/settingsmigrator.cpp
    application/systemproxysession.cpp
    application/defaultsettings.cpp
    infrastructure/coreprocess/corecommandbuilder.cpp
    infrastructure/coreprocess/consoleoutputdecoder.cpp
    infrastructure/coreprocess/coreexecutable.cpp
    infrastructure/coreprocess/devicetrust.cpp
    infrastructure/coreprocess/coreoutputbuffer.cpp
    infrastructure/coreprocess/coreoutputparser.cpp
    core/connectionsessionstate.cpp
    infrastructure/logging/applicationlogfile.cpp
    infrastructure/platform/autostart.cpp
    infrastructure/platform/privileges.cpp
    infrastructure/settings/settingsprofileloader.cpp
    infrastructure/settings/profilesecrets.cpp
    infrastructure/storage/applicationpaths.cpp
    infrastructure/update/updatechecker.cpp
    infrastructure/update/updatemanifest.cpp
    infrastructure/platform/platformsystemproxybackend.cpp
    infrastructure/platform/systemproxyfunctions.cpp
    infrastructure/coreprocess/zjuconnectprocess.cpp
    presentation/presentationhelpers.cpp
    presentation/dialogs/extrasettingwindow/extrasettingwindow.cpp
    presentation/dialogs/settingwindow/settingwindow.cpp
    presentation/dialogs/loginwindow/loginwindow.cpp
    presentation/dialogs/sudowindow/sudowindow.cpp
    presentation/dialogs/ssologinwebview/ssologinwebview.cpp
    presentation/dialogs/authinfowindow/authinfowindow.cpp
    presentation/dialogs/configurationguidedialog/configurationguidedialog.cpp
    presentation/dialogs/deleteprofiledialog/deleteprofiledialog.cpp
    presentation/dialogs/updatedialog/updatedialog.cpp
    presentation/dialogs/graphcaptchawindow/graphcaptchawindow.cpp
    presentation/dialogs/graphcaptchawindow/captchacanvas.cpp
    infrastructure/settings/profilemanager.cpp
    resource.qrc
)

include_directories(${CMAKE_CURRENT_SOURCE_DIR})
set(CMAKE_AUTOUIC_SEARCH_PATHS "${CMAKE_CURRENT_SOURCE_DIR}/presentation/main")

if (WIN32)
    message("Building for Windows")

    enable_language("RC")

    add_executable(${PROJECT_NAME} WIN32
        ${SOURCE_FILES}
        ${CMAKE_CURRENT_SOURCE_DIR}/resource/icon.rc
    )

    set(PLATFORM_LIBS wininet rasapi32 shell32)
elseif(APPLE)
    message("Building for MacOS")
    enable_language(OBJCXX)
    list(APPEND SOURCE_FILES presentation/main/macosstatusitem.mm infrastructure/platform/macoskeychain.mm)
    set(PLATFORM_LIBS "-framework AppKit" "-framework Security")
    
    set(MACOSX_BUNDLE_ICON_FILE icon.icns)
    
    set(app_icon_macos ${CMAKE_CURRENT_SOURCE_DIR}/resource/icon.icns)
    set_source_files_properties(${app_icon_macos} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")

    add_executable(${PROJECT_NAME} MACOSX_BUNDLE
        ${SOURCE_FILES}
        ${app_icon_macos}
    )

    set_target_properties(${PROJECT_NAME}
        PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/resource/Info.plist"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJ_VER}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJ_VER}")
else()
    add_executable(${PROJECT_NAME}
        ${SOURCE_FILES}
    )

    install(
        TARGETS ${PROJECT_NAME}
        RUNTIME DESTINATION bin
    )
endif()

set(QAPPLICATION_CLASS QApplication CACHE STRING "Inheritance class for SingleApplication")

add_subdirectory(singleapplication)

target_link_libraries(${PROJECT_NAME}
        Qt::Core
        Qt::Concurrent
        Qt::Gui
        Qt::Widgets
        Qt::Network
        Qt::Svg
        Qt::Core5Compat
        Qt::WebEngineWidgets
        SingleApplication::SingleApplication
        ${PLATFORM_LIBS}
)

include(CTest)

if(BUILD_TESTING)
    if(APPLE)
        option(EZ4CONNECT_HOST_TESTS "Build tests for the host CPU when cross-compiling the macOS app" OFF)
        if(EZ4CONNECT_HOST_TESTS)
            # The client and SingleApplication targets already have their target architecture.
            set(CMAKE_OSX_ARCHITECTURES "${CMAKE_HOST_SYSTEM_PROCESSOR}")
        endif()
    endif()

    add_executable(profilesecrets_test
        tests/profilesecrets_test.cpp
        infrastructure/settings/profilesecrets.cpp
    )
    target_link_libraries(profilesecrets_test Qt::Core)
    add_test(NAME profilesecrets_test COMMAND profilesecrets_test)

    add_executable(updaterestartstate_test tests/updaterestartstate_test.cpp)
    target_include_directories(updaterestartstate_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(updaterestartstate_test Qt::Core)
    add_test(NAME updaterestartstate_test COMMAND updaterestartstate_test)

    add_executable(connectionuicontroller_test
        tests/connectionuicontroller_test.cpp
        infrastructure/settings/profilesecrets.cpp
        presentation/coordinators/connectionuicontroller.cpp
        presentation/coordinators/authdialogcoordinator.cpp
        presentation/dialogs/loginwindow/loginwindow.cpp
        presentation/dialogs/sudowindow/sudowindow.cpp
        presentation/dialogs/ssologinwebview/ssologinwebview.cpp
        presentation/dialogs/graphcaptchawindow/graphcaptchawindow.cpp
        presentation/dialogs/graphcaptchawindow/captchacanvas.cpp
        presentation/presentationhelpers.cpp
        application/applicationlogger.cpp
        application/coreprocess.h
        application/connectionsession.cpp
        application/systemproxysession.cpp
        core/connectionsessionstate.cpp
        infrastructure/coreprocess/coreexecutable.cpp
        infrastructure/platform/privileges.cpp
        infrastructure/settings/settingsprofileloader.cpp
    )
    target_include_directories(connectionuicontroller_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(connectionuicontroller_test Qt::Core Qt::Concurrent Qt::Gui Qt::Widgets Qt::Network Qt::WebEngineWidgets ${PLATFORM_LIBS})
    add_test(NAME connectionuicontroller_test COMMAND connectionuicontroller_test)
    set_tests_properties(connectionuicontroller_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(applicationlogger_test
        tests/applicationlogger_test.cpp
        application/applicationlogger.cpp
        infrastructure/coreprocess/corecommandbuilder.cpp
        infrastructure/logging/applicationlogfile.cpp
    )
    target_include_directories(applicationlogger_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(applicationlogger_test Qt::Core)
    add_test(NAME applicationlogger_test COMMAND applicationlogger_test)

    add_executable(applicationlogfile_test
        tests/applicationlogfile_test.cpp
        infrastructure/logging/applicationlogfile.cpp
    )
    target_include_directories(applicationlogfile_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(applicationlogfile_test Qt::Core)
    add_test(NAME applicationlogfile_test COMMAND applicationlogfile_test)

    add_executable(corecommandbuilder_test
        tests/corecommandbuilder_test.cpp
        infrastructure/coreprocess/corecommandbuilder.cpp
    )
    target_include_directories(corecommandbuilder_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(corecommandbuilder_test Qt::Core)
    add_test(NAME corecommandbuilder_test COMMAND corecommandbuilder_test)

    add_executable(coreoutputparser_test
        tests/coreoutputparser_test.cpp
        infrastructure/coreprocess/coreoutputparser.cpp
    )
    target_include_directories(coreoutputparser_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(coreoutputparser_test Qt::Core)
    add_test(NAME coreoutputparser_test COMMAND coreoutputparser_test)

    add_executable(coreoutputbuffer_test
        tests/coreoutputbuffer_test.cpp
        infrastructure/coreprocess/coreoutputbuffer.cpp
    )
    target_include_directories(coreoutputbuffer_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(coreoutputbuffer_test Qt::Core)
    add_test(NAME coreoutputbuffer_test COMMAND coreoutputbuffer_test)

    add_executable(settingsprofileloader_test
        tests/settingsprofileloader_test.cpp
        infrastructure/settings/settingsprofileloader.cpp
    )
    target_include_directories(settingsprofileloader_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(settingsprofileloader_test Qt::Core)
    add_test(NAME settingsprofileloader_test COMMAND settingsprofileloader_test)

    add_executable(connectionsessionstate_test
        tests/connectionsessionstate_test.cpp
        core/connectionsessionstate.cpp
    )
    target_include_directories(connectionsessionstate_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(connectionsessionstate_test Qt::Core)
    add_test(NAME connectionsessionstate_test COMMAND connectionsessionstate_test)

    add_executable(connectionsession_test
        tests/connectionsession_test.cpp
        application/coreprocess.h
        application/connectionsession.cpp
        core/connectionsessionstate.cpp
    )
    target_include_directories(connectionsession_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(connectionsession_test Qt::Core)
    add_test(NAME connectionsession_test COMMAND connectionsession_test)

    add_executable(systemproxysession_test
        tests/systemproxysession_test.cpp
        application/systemproxysession.cpp
    )
    target_include_directories(systemproxysession_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(systemproxysession_test Qt::Core Qt::Concurrent)
    add_test(NAME systemproxysession_test COMMAND systemproxysession_test)

    if(APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(platformsystemproxybackend_test
            tests/platformsystemproxybackend_test.cpp
            infrastructure/platform/platformsystemproxybackend.cpp
            infrastructure/platform/systemproxyfunctions.cpp
        )
        target_link_libraries(platformsystemproxybackend_test Qt::Core)
        add_test(NAME platformsystemproxybackend_test COMMAND platformsystemproxybackend_test)
    endif()

    add_executable(zjuconnectprocess_test
        tests/zjuconnectprocess_test.cpp
        application/coreprocess.h
        infrastructure/coreprocess/zjuconnectprocess.cpp
        infrastructure/coreprocess/consoleoutputdecoder.cpp
        infrastructure/coreprocess/corecommandbuilder.cpp
        infrastructure/coreprocess/coreoutputbuffer.cpp
        infrastructure/coreprocess/coreoutputparser.cpp
        infrastructure/platform/privileges.cpp
        infrastructure/storage/applicationpaths.cpp
    )
    target_link_libraries(zjuconnectprocess_test Qt::Core Qt::Core5Compat ${PLATFORM_LIBS})
    add_test(NAME zjuconnectprocess_test COMMAND zjuconnectprocess_test)

    add_executable(coreexecutable_test
        tests/coreexecutable_test.cpp
        infrastructure/coreprocess/coreexecutable.cpp
    )
    target_include_directories(coreexecutable_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(coreexecutable_test Qt::Core)
    add_test(NAME coreexecutable_test COMMAND coreexecutable_test)

    add_executable(updatechecker_test
        tests/updatechecker_test.cpp
        infrastructure/update/updatechecker.cpp
        infrastructure/coreprocess/coreexecutable.cpp
    )
    target_include_directories(updatechecker_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(updatechecker_test Qt::Core Qt::Gui Qt::Widgets Qt::Network Qt::Core5Compat)
    add_test(NAME updatechecker_test COMMAND updatechecker_test)

    add_executable(updatemanifest_test
        tests/updatemanifest_test.cpp
        infrastructure/update/updatemanifest.cpp
    )
    target_include_directories(updatemanifest_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(updatemanifest_test Qt::Core Qt::Network)
    add_test(NAME updatemanifest_test COMMAND updatemanifest_test)

    add_executable(settingsmigrator_test
        tests/settingsmigrator_test.cpp
        application/settingsmigrator.cpp
        application/defaultsettings.cpp
    )
    target_include_directories(settingsmigrator_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(settingsmigrator_test Qt::Core)
    add_test(NAME settingsmigrator_test COMMAND settingsmigrator_test)

    add_executable(profileservice_test
        tests/profileservice_test.cpp
        application/profileservice.cpp
    )
    target_include_directories(profileservice_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(profileservice_test Qt::Core)
    add_test(NAME profileservice_test COMMAND profileservice_test)

    add_executable(profilemanager_test
        tests/profilemanager_test.cpp
        application/profileservice.cpp
        infrastructure/settings/profilemanager.cpp
    )
    target_include_directories(profilemanager_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(profilemanager_test Qt::Core)
    add_test(NAME profilemanager_test COMMAND profilemanager_test)

    add_executable(mainwindowlayout_test
        tests/mainwindowlayout_test.cpp
        presentation/main/mainwindow.ui
    )
    set_target_properties(mainwindowlayout_test PROPERTIES
        AUTOUIC_SEARCH_PATHS "${CMAKE_CURRENT_SOURCE_DIR}/presentation/main")
    target_include_directories(mainwindowlayout_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(mainwindowlayout_test Qt::Core Qt::Gui Qt::Widgets)
    add_test(NAME mainwindowlayout_test COMMAND mainwindowlayout_test)
    set_tests_properties(mainwindowlayout_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(deleteprofiledialog_test
        tests/deleteprofiledialog_test.cpp
        presentation/dialogs/deleteprofiledialog/deleteprofiledialog.cpp
    )
    target_include_directories(deleteprofiledialog_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(deleteprofiledialog_test Qt::Core Qt::Gui Qt::Widgets)
    add_test(NAME deleteprofiledialog_test COMMAND deleteprofiledialog_test)
    set_tests_properties(deleteprofiledialog_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(configurationguidedialog_test
        tests/configurationguidedialog_test.cpp
        infrastructure/settings/profilesecrets.cpp
        presentation/dialogs/configurationguidedialog/configurationguidedialog.cpp
        presentation/dialogs/authinfowindow/authinfowindow.cpp
        infrastructure/coreprocess/consoleoutputdecoder.cpp
        infrastructure/coreprocess/coreexecutable.cpp
    )
    target_include_directories(configurationguidedialog_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(configurationguidedialog_test
        Qt::Core
        Qt::Gui
        Qt::Widgets
        Qt::Core5Compat
    )
    add_test(NAME configurationguidedialog_test COMMAND configurationguidedialog_test)
    set_tests_properties(configurationguidedialog_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    add_executable(graphcaptchawindow_test
        tests/graphcaptchawindow_test.cpp
        presentation/dialogs/graphcaptchawindow/graphcaptchawindow.cpp
        presentation/dialogs/graphcaptchawindow/captchacanvas.cpp
    )
    target_include_directories(graphcaptchawindow_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(graphcaptchawindow_test Qt::Core Qt::Gui Qt::Widgets)
    add_test(NAME graphcaptchawindow_test COMMAND graphcaptchawindow_test)
    set_tests_properties(graphcaptchawindow_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
endif()
