# Installation and packages: Linux .deb (CPack), macOS app bundle, Windows folder (+ Inno Setup in CI).
include(GNUInstallDirs)

if(NOT LIBRECYCLER_GUI)
  return()
endif()
set_target_properties(librecycler PROPERTIES
  MACOSX_BUNDLE_GUI_IDENTIFIER io.github.ohlincha.librecycler
  MACOSX_BUNDLE_BUNDLE_NAME "LibreCycler"
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
  MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
  MACOSX_BUNDLE_ICON_FILE LibreCycler.icns
  MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in)
if(APPLE)
  configure_file(resources/icon.icns ${CMAKE_CURRENT_BINARY_DIR}/LibreCycler.icns COPYONLY)
  target_sources(librecycler PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/LibreCycler.icns)
  set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/LibreCycler.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  install(TARGETS librecycler BUNDLE DESTINATION .)
  install(TARGETS librecycler-cli RUNTIME DESTINATION LibreCycler.app/Contents/MacOS)
elseif(WIN32)
  set(ICON_FILE ${CMAKE_CURRENT_SOURCE_DIR}/resources/icon.ico)
  configure_file(packaging/windows/librecycler.rc ${CMAKE_CURRENT_BINARY_DIR}/librecycler.rc @ONLY)
  target_sources(librecycler PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/librecycler.rc)
  install(TARGETS librecycler librecycler-cli RUNTIME DESTINATION .)
  install(FILES LICENSE DESTINATION . RENAME LICENSE.txt)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
  set(CMAKE_INSTALL_UCRT_LIBRARIES OFF)
  include(InstallRequiredSystemLibraries)
else()
  # the same package, files and names as librecycler up to 0.7.50 (built from the LibreEchem repository): it upgrades them
  install(TARGETS librecycler librecycler-cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES packaging/linux/60-librecycler-thermometer.rules DESTINATION lib/udev/rules.d)
  install(FILES packaging/linux/io.github.ohlincha.librecycler.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES resources/icon.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps RENAME io.github.ohlincha.librecycler.png)
  install(FILES resources/icon.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps RENAME io.github.ohlincha.librecycler.svg)
  install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/librecycler RENAME copyright)

  set(CPACK_GENERATOR DEB)
  set(CPACK_PACKAGE_NAME librecycler)
  set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "Battery cycling: capacity, efficiency, fade and dQ/dV with checks\nReads Neware BTS files (.nda, .ndax) and its own records; capacity and coulombic efficiency per cycle,\nretention and fade, rate tests, interruptions, voltage profiles and dQ/dV, with a simulated cell.\nListens to a running Neware cycler's network traffic (read-only capture through libpcap).")
  # libpcap is loaded at run time for listening (capture permission: setcap, see the help)
  set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-wayland, libpcap0.8t64 | libpcap0.8")
  set(CPACK_PACKAGE_VENDOR "LibreCycler contributors")
  set(CPACK_PACKAGE_CONTACT "LibreCycler contributors <https://github.com/ohlincha/librecycler/issues>")
  set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/ohlincha/librecycler")
  set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
  set(CPACK_STRIP_FILES ON)
  set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
  set(CPACK_DEBIAN_PACKAGE_SECTION science)
  set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${CPACK_PACKAGE_CONTACT}")
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  include(CPack)
endif()
