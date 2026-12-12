# ss_license: the embedded licence texts `spirula --licenses` prints, and what
# gui.conf records about models (which weights files the user chose).
#
# A leaf like ss_i18n. The GUI and the CLI link it; the inference layer does
# not (nn/io/OwnWeights.h takes a callback).

add_library(ss_license STATIC
    ${SS_SRC}/core/LicenseTexts.cpp
    ${SS_SRC}/core/SettingsPath.cpp
    ${SS_SRC}/core/ModelWeights.cpp)
target_include_directories(ss_license PUBLIC ${SS_SRC})
target_compile_options(ss_license PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_license PROPERTY CXX_STANDARD 17)
