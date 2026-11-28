cmake_minimum_required( VERSION 3.16 )

# JSON for Modern C++ 3.12.0 (single header, MIT, LICENSE.MIT). Header-only;
# the thirdparty directory is already an include root, so consumers include
# <nlohmann/json.hpp> and link this target only to record the dependency.
add_library( nlohmann INTERFACE )
