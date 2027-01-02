# Exercise the actual install rules in a private staging directory.
set(ENV{DESTDIR} "${CMAKE_CURRENT_BINARY_DIR}/install-test-${config}")
set(prefix "$ENV{DESTDIR}/airgap-test")
execute_process(COMMAND "${CMAKE_COMMAND}" --install . --config "${config}" --prefix /airgap-test
                COMMAND_ERROR_IS_FATAL ANY)
foreach(file IN ITEMS airgapConfig.cmake airgapTargets.cmake airgapConfigVersion.cmake)
  if(NOT EXISTS "${prefix}/${libdir}/cmake/airgap/${file}")
    message(FATAL_ERROR "Missing installed ${file}")
  endif()
endforeach()
unset(ENV{LD_LIBRARY_PATH})
execute_process(COMMAND "${prefix}/${bindir}/airgap_cli" info COMMAND_ERROR_IS_FATAL ANY)
