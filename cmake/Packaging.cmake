# Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published
# by the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# SPDX-License-Identifier: AGPL-3.0-or-later

# Install components (one per package) and CPack for .deb/.rpm (PKG-2). Windows packages: packaging/windows,
# macOS packages: packaging/macos (both use the built programs directly or cmake --install per component).
if(WIN32)
  # Icon of the programs.
  set(icon "${PROJECT_SOURCE_DIR}/packaging/windows/wolng.rc")
  foreach(program IN ITEMS wolng wolngd)
    target_sources(${program} PRIVATE "${icon}")
  endforeach()
  set_source_files_properties("${icon}" TARGET_DIRECTORY wolng PROPERTIES
                              INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/assets"
                              OBJECT_DEPENDS "${PROJECT_SOURCE_DIR}/assets/wolng.ico")
  return()
endif()

# Package versions may not contain "-" (RPM); 1.2.3-dev becomes 1.2.3~dev.
string(REPLACE "-" "~" WOLNG_PACKAGE_VERSION "${WOLNG_VERSION}")
if(NOT WOLNG_PACKAGE_VERSION MATCHES "^[0-9]")
  set(WOLNG_PACKAGE_VERSION "0.0.0~${WOLNG_PACKAGE_VERSION}")
endif()

install(TARGETS wolng RUNTIME DESTINATION bin COMPONENT wolng)
install(TARGETS wolngd RUNTIME DESTINATION bin COMPONENT wolngd)
install(TARGETS wolng_sdk LIBRARY DESTINATION lib/wolng COMPONENT wolngd)
# One package per module binary (E-88, LOAD-1): wolng-<module>.
set(WOLNG_MODULE_PACKAGES "")
foreach(module IN LISTS WOLNG_MODULE_BINARIES)
  install(TARGETS ${module} LIBRARY DESTINATION lib/wolng/modules COMPONENT ${module})
  list(APPEND WOLNG_MODULE_PACKAGES ${module})
endforeach()

if(APPLE)
  install(DIRECTORY "${CMAKE_BINARY_DIR}/WOLng.bundle" DESTINATION lib/wolng COMPONENT wolng-common)
  return()
endif()

install(DIRECTORY "${CMAKE_BINARY_DIR}/locale/" DESTINATION share/locale COMPONENT wolng-common)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/NOTICE" DESTINATION share/doc/wolng-common
        COMPONENT wolng-common)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/wolngd.service" DESTINATION lib/systemd/system COMPONENT wolngd)
set(WOLNG_UNIT wolngd.service)
# Control files by name: packaging/wolngd/{postinst,prerm,postrm}, packaging/module/{postinst,postrm}.
foreach(script IN ITEMS wolngd/postinst wolngd/prerm wolngd/postrm module/postinst module/postrm)
  get_filename_component(name "${script}" NAME)
  set(source "${name}")
  if(script MATCHES "^module/")
    set(source module)
  endif()
  configure_file("${PROJECT_SOURCE_DIR}/packaging/linux/${source}.in" "${CMAKE_BINARY_DIR}/packaging/${script}" @ONLY
                 FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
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
set(CPACK_COMPONENTS_ALL wolng wolng-common wolngd ${WOLNG_MODULE_PACKAGES})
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
set(summary_wolngd "WOLng service: shuts down and restarts this host, runs own profiles and loads modules")
set(summary_wolng-relay "WOLng module relay: forwards packets to other networks")
set(summary_wolng-libvirt "WOLng module libvirt: starts and stops libvirt VMs")
set(summary_wolng-docker-container "WOLng module docker-container: starts and stops Docker containers")
set(summary_wolng-docker-compose "WOLng module docker-compose: starts and stops Compose stacks")
set(summary_wolng-docker-portainer "WOLng module docker-portainer: starts, stops and updates Portainer stacks")

include(CPackComponent)
foreach(component IN LISTS CPACK_COMPONENTS_ALL)
  string(TOUPPER "${component}" upper)
  # Same version of everything (E-83); modules also need wolngd.
  set(depends "")
  if(component IN_LIST WOLNG_MODULE_PACKAGES)
    set(depends DEPENDS wolng-common wolngd)
    set(CPACK_RPM_${upper}_PACKAGE_REQUIRES
        "wolng-common = ${WOLNG_PACKAGE_VERSION}, wolngd = ${WOLNG_PACKAGE_VERSION}")
    set(scripts "${CMAKE_BINARY_DIR}/packaging/module")
    set(CPACK_DEBIAN_${upper}_PACKAGE_CONTROL_EXTRA "${scripts}/postinst;${scripts}/postrm")
    set(CPACK_RPM_${upper}_POST_INSTALL_SCRIPT_FILE "${scripts}/postinst")
    set(CPACK_RPM_${upper}_POST_UNINSTALL_SCRIPT_FILE "${scripts}/postrm")
  elseif(NOT component STREQUAL "wolng-common")
    set(depends DEPENDS wolng-common)
    set(CPACK_RPM_${upper}_PACKAGE_REQUIRES "wolng-common = ${WOLNG_PACKAGE_VERSION}")
  endif()
  cpack_add_component(${component} DESCRIPTION "${summary_${component}}" ${depends})
  set(CPACK_DEBIAN_${upper}_PACKAGE_NAME "${component}")
  set(CPACK_RPM_${upper}_PACKAGE_NAME "${component}")
  set(CPACK_RPM_${upper}_PACKAGE_SUMMARY "${summary_${component}}")
endforeach()
set(scripts "${CMAKE_BINARY_DIR}/packaging/wolngd")
set(CPACK_DEBIAN_WOLNGD_PACKAGE_CONTROL_EXTRA "${scripts}/postinst;${scripts}/prerm;${scripts}/postrm")
set(CPACK_RPM_WOLNGD_POST_INSTALL_SCRIPT_FILE "${scripts}/postinst")
set(CPACK_RPM_WOLNGD_PRE_UNINSTALL_SCRIPT_FILE "${scripts}/prerm")
set(CPACK_RPM_WOLNGD_POST_UNINSTALL_SCRIPT_FILE "${scripts}/postrm")
# wolngd replaces the former services (E-88); the relay module package keeps the name of the former program.
set(CPACK_DEBIAN_WOLNGD_PACKAGE_REPLACES "wolng-vmd, wolng-hostd")
set(CPACK_DEBIAN_WOLNGD_PACKAGE_CONFLICTS "wolng-vmd, wolng-hostd")
set(CPACK_RPM_WOLNGD_PACKAGE_OBSOLETES "wolng-vmd, wolng-hostd")
set(CPACK_DEBIAN_WOLNG-LIBVIRT_PACKAGE_DEPENDS "libvirt0")
set(CPACK_RPM_WOLNG-LIBVIRT_PACKAGE_REQUIRES
    "wolng-common = ${WOLNG_PACKAGE_VERSION}, wolngd = ${WOLNG_PACKAGE_VERSION}, libvirt-libs")
set(CPACK_DEBIAN_WOLNG-DOCKER-CONTAINER_PACKAGE_RECOMMENDS "docker-ce | docker.io | moby-engine")
set(CPACK_RPM_WOLNG-DOCKER-CONTAINER_PACKAGE_SUGGESTS "docker-ce")
set(CPACK_DEBIAN_WOLNG-DOCKER-COMPOSE_PACKAGE_DEPENDS "docker-compose-plugin | docker-compose-v2")
set(CPACK_RPM_WOLNG-DOCKER-COMPOSE_PACKAGE_REQUIRES
    "wolng-common = ${WOLNG_PACKAGE_VERSION}, wolngd = ${WOLNG_PACKAGE_VERSION}, docker-compose-plugin")
include(CPack)
