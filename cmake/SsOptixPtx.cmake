include("${CMAKE_CURRENT_LIST_DIR}/SsEmbed.cmake")
file(READ "${SS_PTX}" _hex HEX)
ss_hex_to_literal("${_hex}" _bytes)
file(WRITE "${SS_HEADER}" "static constexpr char kLidarPtx[] =\n${_bytes};\n")
