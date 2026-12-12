# ss_license: what gui.conf records about models -- which licences the user has
# accepted (with their full texts) and which weights files they chose.
#
# A leaf like ss_i18n. The GUI, the CLI and any model that gates a download
# link it; the inference layer does not (nn/io/Fetch.h and nn/io/OwnWeights.h
# take callbacks). Families beyond the built-in ones register themselves with
# license::register_terms().

add_library(ss_license STATIC
    ${SS_SRC}/core/LicenseConsent.cpp
    ${SS_SRC}/core/LicenseTexts.cpp
    ${SS_SRC}/core/ModelWeights.cpp)
target_include_directories(ss_license PUBLIC ${SS_SRC})
target_compile_options(ss_license PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_license PROPERTY CXX_STANDARD 17)
