include_guard(GLOBAL)

function(license_byte_array text output)
  # Match the line endings used by the original compiled text literals.
  string(REPLACE "\r\n" "\n" text "${text}")
  string(HEX "${text}" bytes)
  string(REPEAT "." 48 row)
  string(REGEX REPLACE "(${row})" "\\1\n" bytes "${bytes}")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
  set("${output}" "${bytes}" PARENT_SCOPE)
endfunction()
