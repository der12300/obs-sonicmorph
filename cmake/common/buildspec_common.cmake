# Common build dependencies module

include_guard(GLOBAL)

# _check_deps_version: Checks for obs-deps VERSION file in prefix paths
function(_check_deps_version version)
  set(found FALSE)

  foreach(path IN LISTS CMAKE_PREFIX_PATH)
    if(EXISTS "${path}/share/obs-deps/VERSION")
      if(dependency STREQUAL qt6 AND NOT EXISTS "${path}/lib/cmake/Qt6/Qt6Config.cmake")
        set(found FALSE)
        continue()
      endif()

      file(READ "${path}/share/obs-deps/VERSION" _check_version)
      string(REPLACE "\n" "" _check_version "${_check_version}")
      string(REPLACE "-" "." _check_version "${_check_version}")
      string(REPLACE "-" "." version "${version}")

      if(_check_version VERSION_EQUAL version)
        set(found TRUE)
        break()
      elseif(_check_version VERSION_LESS version)
        message(
          AUTHOR_WARNING
          "Older ${label} version detected in ${path}: \n"
          "Found ${_check_version}, require ${version}"
        )
        list(REMOVE_ITEM CMAKE_PREFIX_PATH "${path}")
        list(APPEND CMAKE_PREFIX_PATH "${path}")
        set(CMAKE_PREFIX_PATH ${CMAKE_PREFIX_PATH})
        continue()
      else()
        message(
          AUTHOR_WARNING
          "Newer ${label} version detected in ${path}: \n"
          "Found ${_check_version}, require ${version}"
        )
        set(found TRUE)
        break()
      endif()
    endif()
  endforeach()

  return(PROPAGATE found CMAKE_PREFIX_PATH)
endfunction()

# _setup_obs_studio: Create obs-studio build project, then build libobs and obs-frontend-api
function(_setup_obs_studio)
  set(_obs_stamp "${dependencies_dir}/.obs_built_${_obs_version}_${arch}")
  if(EXISTS "${_obs_stamp}" AND EXISTS "${dependencies_dir}/lib/cmake/libobs/libobsConfig.cmake")
    message(STATUS "OBS ${label} (${_obs_version} - ${arch}) already built in cache - skipping")
    return()
  endif()

  if(NOT libobs_DIR)
    set(_is_fresh --fresh)
  endif()

  if(OS_MACOS AND arch STREQUAL "universal")
    # OBS Studio 33.0.0 uses CMake OBJECT libraries (libobs-core-modules, libobs-version)
    # which Xcode cannot compile multi-arch in a single pass. Build arm64 and x86_64
    # slices separately and lipo-merge the installed binaries into true Universal artifacts.
    foreach(_slice IN ITEMS arm64 x86_64)
      if(_slice STREQUAL "arm64")
        set(_slice_prefix "${dependencies_dir}")
      else()
        set(_slice_prefix "${dependencies_dir}/_obs_${_slice}")
        file(REMOVE_RECURSE "${_slice_prefix}")
      endif()

      message(STATUS "Configure ${label} (${_slice})")
      execute_process(
        COMMAND
          "${CMAKE_COMMAND}" -S "${dependencies_dir}/${_obs_destination}" -B
          "${dependencies_dir}/${_obs_destination}/build_${_slice}" -G "Xcode"
          "-DCMAKE_OSX_ARCHITECTURES:STRING=${_slice}"
          "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
          "-DCMAKE_XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH:STRING=NO"
          -DOBS_CMAKE_VERSION:STRING=3.0.0 -DENABLE_PLUGINS:BOOL=OFF -DENABLE_FRONTEND:BOOL=OFF
          -DENABLE_SCRIPTING:BOOL=OFF -DENABLE_BROWSER:BOOL=OFF
          -DOBS_VERSION_OVERRIDE:STRING=${_obs_version}
          "-DCMAKE_PREFIX_PATH=${CMAKE_PREFIX_PATH}" --fresh
        RESULT_VARIABLE _process_result
        COMMAND_ERROR_IS_FATAL ANY
      )
      message(STATUS "Build ${label} (Release - ${_slice})")
      execute_process(
        COMMAND
          "${CMAKE_COMMAND}" --build "build_${_slice}" --target obs-frontend-api --config Release --parallel --
          ONLY_ACTIVE_ARCH=NO "ARCHS=${_slice}"
        WORKING_DIRECTORY "${dependencies_dir}/${_obs_destination}"
        RESULT_VARIABLE _process_result
        COMMAND_ERROR_IS_FATAL ANY
      )
      message(STATUS "Install ${label} (Release - ${_slice})")
      execute_process(
        COMMAND
          "${CMAKE_COMMAND}" --install "build_${_slice}" --component Development --config Release --prefix
          "${_slice_prefix}"
        WORKING_DIRECTORY "${dependencies_dir}/${_obs_destination}"
        RESULT_VARIABLE _process_result
        COMMAND_ERROR_IS_FATAL ANY
      )
    endforeach()

    message(STATUS "Merging arm64 + x86_64 slices into Universal libobs & obs-frontend-api via lipo")
    foreach(_rel_bin IN ITEMS "Frameworks/libobs.framework/libobs" "lib/obs-frontend-api.dylib")
      set(_arm_path "${dependencies_dir}/${_rel_bin}")
      set(_x64_path "${dependencies_dir}/_obs_x86_64/${_rel_bin}")
      if(EXISTS "${_arm_path}" AND EXISTS "${_x64_path}")
        get_filename_component(_arm_real "${_arm_path}" REALPATH)
        get_filename_component(_x64_real "${_x64_path}" REALPATH)
        execute_process(
          COMMAND /usr/bin/lipo -create "${_arm_real}" "${_x64_real}" -output "${_arm_real}.universal"
          COMMAND_ERROR_IS_FATAL ANY
        )
        file(RENAME "${_arm_real}.universal" "${_arm_real}")
        execute_process(COMMAND /usr/bin/lipo -info "${_arm_real}")
      else()
        message(FATAL_ERROR "Expected OBS slice binary missing: ${_arm_path} or ${_x64_path}")
      endif()
    endforeach()

    file(REMOVE_RECURSE "${dependencies_dir}/_obs_x86_64")
    file(WRITE "${_obs_stamp}" "ok\n")
    return()
  endif()

  if(OS_WINDOWS)
    set(_cmake_generator "${CMAKE_GENERATOR}")
    set(_cmake_arch -A "${arch},version=${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
    set(
      _cmake_extra
      "-DCMAKE_SYSTEM_VERSION=${CMAKE_SYSTEM_VERSION}"
      "-DENABLE_SCRIPTING:BOOL=OFF"
      "-DENABLE_BROWSER:BOOL=OFF"
      "-DCMAKE_COMPILE_WARNING_AS_ERROR:BOOL=OFF"
      "-DCMAKE_C_FLAGS=/wd4244"
    )
  elseif(OS_MACOS)
    set(_cmake_generator "Xcode")
    set(_cmake_arch "-DCMAKE_OSX_ARCHITECTURES:STRING=${CMAKE_OSX_ARCHITECTURES}")
    set(
      _cmake_extra
      "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
      "-DENABLE_SCRIPTING:BOOL=OFF"
      "-DENABLE_BROWSER:BOOL=OFF"
    )
  endif()

  message(STATUS "Configure ${label} (${arch})")
  execute_process(
    COMMAND
      "${CMAKE_COMMAND}" -S "${dependencies_dir}/${_obs_destination}" -B
      "${dependencies_dir}/${_obs_destination}/build_${arch}" -G "${_cmake_generator}" ${_cmake_arch}
      -DOBS_CMAKE_VERSION:STRING=3.0.0 -DENABLE_PLUGINS:BOOL=OFF -DENABLE_FRONTEND:BOOL=OFF
      -DOBS_VERSION_OVERRIDE:STRING=${_obs_version} "-DCMAKE_PREFIX_PATH=${CMAKE_PREFIX_PATH}" ${_is_fresh}
      ${_cmake_extra}
    RESULT_VARIABLE _process_result
    COMMAND_ERROR_IS_FATAL ANY
  )
  message(STATUS "Configure ${label} (${arch}) - done")

  if(NOT DEFINED ENV{CI} AND NOT SKIP_OBS_DEBUG_BUILD)
    message(STATUS "Build ${label} (Debug - ${arch})")
    execute_process(
      COMMAND "${CMAKE_COMMAND}" --build build_${arch} --target obs-frontend-api --config Debug --parallel
      WORKING_DIRECTORY "${dependencies_dir}/${_obs_destination}"
      RESULT_VARIABLE _process_result
      COMMAND_ERROR_IS_FATAL ANY
    )
    message(STATUS "Build ${label} (Debug - ${arch}) - done")
  endif()

  message(STATUS "Build ${label} (Release - ${arch})")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" --build build_${arch} --target obs-frontend-api --config Release --parallel
    WORKING_DIRECTORY "${dependencies_dir}/${_obs_destination}"
    RESULT_VARIABLE _process_result
    COMMAND_ERROR_IS_FATAL ANY
  )
  message(STATUS "Build ${label} (Release - ${arch}) - done")

  message(STATUS "Install ${label} (${arch})")
  if(NOT DEFINED ENV{CI} AND NOT SKIP_OBS_DEBUG_BUILD)
    execute_process(
      COMMAND
        "${CMAKE_COMMAND}" --install build_${arch} --component Development --config Debug --prefix "${dependencies_dir}"
      WORKING_DIRECTORY "${dependencies_dir}/${_obs_destination}"
      RESULT_VARIABLE _process_result
      COMMAND_ERROR_IS_FATAL ANY
    )
  endif()
  execute_process(
    COMMAND
      "${CMAKE_COMMAND}" --install build_${arch} --component Development --config Release --prefix "${dependencies_dir}"
    WORKING_DIRECTORY "${dependencies_dir}/${_obs_destination}"
    RESULT_VARIABLE _process_result
    COMMAND_ERROR_IS_FATAL ANY
  )
  message(STATUS "Install ${label} (${arch}) - done")
  file(WRITE "${_obs_stamp}" "ok\n")
endfunction()

# _check_dependencies: Fetch and extract pre-built OBS build dependencies
function(_check_dependencies)
  file(READ "${CMAKE_CURRENT_SOURCE_DIR}/buildspec.json" buildspec)

  string(JSON dependency_data GET ${buildspec} dependencies)

  foreach(dependency IN LISTS dependencies_list)
    string(JSON data GET ${dependency_data} ${dependency})
    string(JSON version GET ${data} version)
    string(JSON hash GET ${data} hashes ${platform})
    string(JSON url GET ${data} baseUrl)
    string(JSON label GET ${data} label)
    string(JSON revision ERROR_VARIABLE error GET ${data} revision ${platform})

    message(STATUS "Setting up ${label} (${arch})")

    set(file "${${dependency}_filename}")
    set(destination "${${dependency}_destination}")
    string(REPLACE "VERSION" "${version}" file "${file}")
    string(REPLACE "VERSION" "${version}" destination "${destination}")
    string(REPLACE "ARCH" "${arch}" file "${file}")
    string(REPLACE "ARCH" "${arch}" destination "${destination}")
    if(revision)
      string(REPLACE "_REVISION" "_v${revision}" file "${file}")
      string(REPLACE "-REVISION" "-v${revision}" file "${file}")
    else()
      string(REPLACE "_REVISION" "" file "${file}")
      string(REPLACE "-REVISION" "" file "${file}")
    endif()

    if(EXISTS "${dependencies_dir}/.dependency_${dependency}_${arch}.sha256")
      file(
        READ
        "${dependencies_dir}/.dependency_${dependency}_${arch}.sha256"
        OBS_DEPENDENCY_${dependency}_${arch}_HASH
      )
    endif()

    set(skip FALSE)
    if(dependency STREQUAL prebuilt OR dependency STREQUAL qt6)
      if(OBS_DEPENDENCY_${dependency}_${arch}_HASH STREQUAL ${hash})
        _check_deps_version(${version})

        if(found)
          set(skip TRUE)
        endif()
      endif()
    endif()

    if(skip)
      message(STATUS "Setting up ${label} (${arch}) - skipped")
      continue()
    endif()

    if(dependency STREQUAL obs-studio)
      set(url ${url}/${file})
    else()
      set(url ${url}/${version}/${file})
    endif()

    if(NOT EXISTS "${dependencies_dir}/${file}")
      message(STATUS "Downloading ${url}")
      file(DOWNLOAD "${url}" "${dependencies_dir}/${file}" STATUS download_status EXPECTED_HASH SHA256=${hash})

      list(GET download_status 0 error_code)
      list(GET download_status 1 error_message)
      if(error_code GREATER 0)
        message(STATUS "Downloading ${url} - Failure")
        message(FATAL_ERROR "Unable to download ${url}, failed with error: ${error_message}")
        file(REMOVE "${dependencies_dir}/${file}")
      else()
        message(STATUS "Downloading ${url} - done")
      endif()
    endif()

    if(NOT OBS_DEPENDENCY_${dependency}_${arch}_HASH STREQUAL ${hash})
      file(REMOVE_RECURSE "${dependencies_dir}/${destination}")
    endif()

    if(NOT EXISTS "${dependencies_dir}/${destination}")
      file(MAKE_DIRECTORY "${dependencies_dir}/${destination}")
      if(dependency STREQUAL obs-studio)
        file(ARCHIVE_EXTRACT INPUT "${dependencies_dir}/${file}" DESTINATION "${dependencies_dir}")
      else()
        file(ARCHIVE_EXTRACT INPUT "${dependencies_dir}/${file}" DESTINATION "${dependencies_dir}/${destination}")
      endif()
    endif()

    file(WRITE "${dependencies_dir}/.dependency_${dependency}_${arch}.sha256" "${hash}")

    if(dependency STREQUAL prebuilt)
      list(APPEND CMAKE_PREFIX_PATH "${dependencies_dir}/${destination}")
    elseif(dependency STREQUAL qt6)
      list(APPEND CMAKE_PREFIX_PATH "${dependencies_dir}/${destination}")
    elseif(dependency STREQUAL obs-studio)
      set(_obs_version ${version})
      set(_obs_destination "${destination}")
      list(APPEND CMAKE_PREFIX_PATH "${dependencies_dir}")
    endif()

    message(STATUS "Setting up ${label} (${arch}) - done")
  endforeach()

  list(REMOVE_DUPLICATES CMAKE_PREFIX_PATH)

  set(CMAKE_PREFIX_PATH ${CMAKE_PREFIX_PATH} CACHE PATH "CMake prefix search path" FORCE)

  _setup_obs_studio()
endfunction()
