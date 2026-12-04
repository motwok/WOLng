# SPDX-License-Identifier: AGPL-3.0-or-later
# Install components (one per package) and CPack for .deb/.rpm (PKG-2). Windows packages: packaging/windows,
# macOS packages: packaging/macos (both use the built programs directly or cmake --install per component).
if(WIN32)
  return()
endif()

# Package versions may not contain "-" (RPM); 1.2.3-dev becomes 1.2.3~dev.
string(REPLACE "-" "~" WOLNG_PACKAGE_VERSION "${WOLNG_VERSION}")
if(NOT WOLNG_PACKAGE_VERSION MATCHES "^[0-9]")
  set(WOLNG_PACKAGE_VERSION "0.0.0~${WOLNG_PACKAGE_VERSION}")
endif()

set(WOLNG_SERVICES wolngd)

install(TARGETS wolng RUNTIME DESTINATION bin COMPONENT wolng)
foreach(program IN LISTS WOLNG_SERVICES)
  install(TARGETS ${program} RUNTIME DESTINATION bin COMPONENT ${program})
endforeach()
# wolng_sdk and the module binaries (LOAD-1, LOAD-5).
install(TARGETS wolng_sdk LIBRARY DESTINATION lib/wolng COMPONENT wolngd)
install(TARGETS ${WOLNG_MODULE_BINARIES} LIBRARY DESTINATION lib/wolng/modules COMPONENT wolngd)

if(APPLE)
  install(DIRECTORY "${CMAKE_BINARY_DIR}/WOLng.bundle" DESTINATION lib/wolng COMPONENT wolng-common)
  return()
endif()

install(DIRECTORY "${CMAKE_BINARY_DIR}/locale/" DESTINATION share/locale COMPONENT wolng-common)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/NOTICE" DESTINATION share/doc/wolng-common
        COMPONENT wolng-common)
foreach(program IN LISTS WOLNG_SERVICES)
  install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/${program}.service" DESTINATION lib/systemd/system
          COMPONENT ${program})
  foreach(script postinst prerm postrm)
    set(WOLNG_UNIT "${program}.service")
    configure_file("${PROJECT_SOURCE_DIR}/packaging/linux/${script}.in" "${CMAKE_BINARY_DIR}/packaging/${program}/${script}"
                   @ONLY FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ
                   WORLD_EXECUTE)
  endforeach()
endforeach()

set(CPACK_PACKAGE_NAME wolng)
set(CPACK_PACKAGE_VERSION "${WOLNG_PACKAGE_VERSION}")
set(CPACK_PACKAGE_VENDOR "Emmo Emminghaus")
set(CPACK_PACKAGE_CONTACT "Emmo Emminghaus")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/motwok/WOLng")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_GENERATOR DEB RPM)
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_RPM_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL wolng wolng-common ${WOLNG_SERVICES})
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_SECTION net)
set(CPACK_DEBIAN_ENABLE_COMPONENT_DEPENDS ON)
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_LICENSE "AGPL-3.0-or-later")
set(CPACK_RPM_PACKAGE_URL "${CPACK_PACKAGE_HOMEPAGE_URL}")
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION /usr/lib/systemd /usr/lib/systemd/system /usr/share/locale
    /usr/share/locale/de /usr/share/locale/de/LC_MESSAGES /usr/share/doc)

set(summary_wolng "WOLng sender: Wake-on-LAN and power actions secured with a one-time code")
set(summary_wolng-common "WOLng shared files: translations and license")
set(summary_wolngd "WOLng service: host, relay, libvirt, Docker and own profiles")

include(CPackComponent)
foreach(component IN LISTS CPACK_COMPONENTS_ALL)
  string(TOUPPER "${component}" upper)
  set(depends "")
  if(NOT component STREQUAL "wolng-common")
    set(depends DEPENDS wolng-common)
    set(CPACK_RPM_${upper}_PACKAGE_REQUIRES "wolng-common = ${WOLNG_PACKAGE_VERSION}")
  endif()
  cpack_add_component(${component} DESCRIPTION "${summary_${component}}" ${depends})
  set(CPACK_DEBIAN_${upper}_PACKAGE_NAME "${component}")
  set(CPACK_RPM_${upper}_PACKAGE_NAME "${component}")
  set(CPACK_RPM_${upper}_PACKAGE_SUMMARY "${summary_${component}}")
endforeach()
foreach(program IN LISTS WOLNG_SERVICES)
  string(TOUPPER "${program}" upper)
  set(scripts "${CMAKE_BINARY_DIR}/packaging/${program}")
  set(CPACK_DEBIAN_${upper}_PACKAGE_CONTROL_EXTRA "${scripts}/postinst;${scripts}/prerm;${scripts}/postrm")
  set(CPACK_RPM_${upper}_POST_INSTALL_SCRIPT_FILE "${scripts}/postinst")
  set(CPACK_RPM_${upper}_PRE_UNINSTALL_SCRIPT_FILE "${scripts}/prerm")
  set(CPACK_RPM_${upper}_POST_UNINSTALL_SCRIPT_FILE "${scripts}/postrm")
endforeach()
set(CPACK_DEBIAN_WOLNGD_PACKAGE_RECOMMENDS libvirt0)
set(CPACK_RPM_WOLNGD_PACKAGE_SUGGESTS libvirt-libs)
include(CPack)
