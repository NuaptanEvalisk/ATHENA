# Portable presenter TLS sidecar: Go's BSD-licensed standard library only.
find_program(ATHENA_GO go REQUIRED)
set(presenter_tls_exe "${CMAKE_CURRENT_BINARY_DIR}/athena-presenter-tls${CMAKE_EXECUTABLE_SUFFIX}")
string(TOLOWER "${CMAKE_SYSTEM_NAME}" presenter_goos)
if(presenter_goos STREQUAL "windows")
  set(presenter_goarch "GOARCH=amd64")
endif()
add_custom_command(OUTPUT "${presenter_tls_exe}"
  COMMAND "${CMAKE_COMMAND}" -E env CGO_ENABLED=0 "GOOS=${presenter_goos}" ${presenter_goarch}
    "${ATHENA_GO}" build -trimpath "-ldflags=-s -w" -o "${presenter_tls_exe}" "${CMAKE_CURRENT_LIST_DIR}/presenter.go"
  DEPENDS "${CMAKE_CURRENT_LIST_DIR}/presenter.go" VERBATIM)
add_custom_target(presenter_tls_helper DEPENDS "${presenter_tls_exe}")
