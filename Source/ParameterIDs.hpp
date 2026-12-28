#pragma once

//==============================================================================
// Parameter IDs for ChameleonDither (all lowercase snake_case, chmd_ prefix)
namespace ParameterIDs
{
    inline constexpr const char* mode    = "chmd_mode";     // float 0=TPDF Wide, 1=Benford Wide (default 1)
    inline constexpr const char* bits    = "chmd_bits";     // float 16/24 switch, default 16
    inline constexpr const char* shaping = "chmd_shaping";  // bool, default false (TPDF Wide only)
    inline constexpr const char* bypass  = "chmd_bypass";   // bool, default false
}
