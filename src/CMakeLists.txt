add_subdirectory(kcm)

set(better_blur_dx_SOURCES
    blur.cpp
    blur.qrc
    blur_cache.cpp
    body_mask.cpp
    main.cpp
    refraction_pass.cpp
    rounded_corners_pass.cpp
    utils.cpp
    window.cpp
    window_body.cpp
    window_manager.cpp
    window_shape_pass.cpp
)

# Processes whole pictures, vectorizing that makes it several times as fast
set_source_files_properties(body_mask.cpp PROPERTIES COMPILE_OPTIONS -O3)

kconfig_add_kcfg_files(better_blur_dx_SOURCES
    blurconfig.kcfgc
)

if(BBDX_X11)
    add_library(better_blur_dx MODULE ${better_blur_dx_SOURCES})
    target_link_libraries(better_blur_dx PRIVATE
        KDecoration3::KDecoration
        KF6::ConfigGui
        KWinX11::kwin
        ${XCB_LIBRARIES}
    )
    target_compile_definitions(better_blur_dx PRIVATE
                               KWIN_VERSION_MAJOR=${KWin_VERSION_MAJOR}
                               KWIN_VERSION_MINOR=${KWin_VERSION_MINOR}
                               KWIN_VERSION_PATCH=${KWin_VERSION_PATCH}
                               BBDX_X11)
    install(TARGETS better_blur_dx DESTINATION ${KDE_INSTALL_PLUGINDIR}/kwin-x11/effects/plugins)
else()
    add_library(better_blur_dx MODULE ${better_blur_dx_SOURCES})
    target_link_libraries(better_blur_dx PRIVATE
        KDecoration3::KDecoration
        KF6::ConfigGui
        KWin::kwin
        ${XCB_LIBRARIES}
    )
    target_compile_definitions(better_blur_dx PRIVATE
                               KWIN_VERSION_MAJOR=${KWin_VERSION_MAJOR}
                               KWIN_VERSION_MINOR=${KWin_VERSION_MINOR}
                               KWIN_VERSION_PATCH=${KWin_VERSION_PATCH})
    install(TARGETS better_blur_dx DESTINATION ${KDE_INSTALL_PLUGINDIR}/kwin/effects/plugins)
endif()

if (BBDX_DEBUG)
    target_compile_definitions(better_blur_dx PRIVATE BBDX_DEBUG)
endif()

target_compile_options(better_blur_dx PRIVATE -Wall -Wextra -Wunused -Wpedantic)
