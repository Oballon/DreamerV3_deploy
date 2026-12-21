# Standalone native build. Offline check has no SDK or state machine.
# Shadow inference is read-only; dreamer_deploy also contains a timed motion path.
cmake_minimum_required(VERSION 3.10)
project(dreamer_offline LANGUAGES CXX)

if(CMAKE_CROSSCOMPILING)
    message(FATAL_ERROR "Use the target machine's native compiler")
endif()
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" arch)
if(arch MATCHES "^(aarch64|arm64)$")
    set(platform arm)
elseif(arch MATCHES "^(x86_64|amd64)$")
    set(platform x86)
else()
    message(FATAL_ERROR "Unsupported native architecture: ${arch}")
endif()

get_filename_component(repo "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(EIGEN_ROOT "${repo}/third_party/eigen" CACHE PATH "Eigen header directory")
set(ONNX_RUNTIME_ROOT "${repo}/third_party/onnxruntime/${platform}" CACHE PATH "Native ONNX Runtime root")
if(NOT EXISTS "${EIGEN_ROOT}/Eigen/Dense" OR
   NOT EXISTS "${ONNX_RUNTIME_ROOT}/include/onnxruntime_cxx_api.h")
    message(FATAL_ERROR "Missing Eigen or native ONNX Runtime headers")
endif()
find_library(ORT_LIBRARY NAMES onnxruntime PATHS "${ONNX_RUNTIME_ROOT}/lib" NO_DEFAULT_PATH)
if(NOT ORT_LIBRARY)
    message(FATAL_ERROR "Missing native ONNX Runtime library in ${ONNX_RUNTIME_ROOT}/lib")
endif()

add_executable(dreamer_offline_check
    "${repo}/run_policy/lite3_dreamer_policy.cpp" dreamer_offline_check.cpp)
set_target_properties(dreamer_offline_check PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF BUILD_RPATH "${ONNX_RUNTIME_ROOT}/lib")
target_compile_definitions(dreamer_offline_check PRIVATE DREAMER_OFFLINE_ONLY=1)
target_include_directories(dreamer_offline_check PRIVATE
    "${repo}/types" "${repo}/run_policy" "${EIGEN_ROOT}" "${ONNX_RUNTIME_ROOT}/include")
target_link_libraries(dreamer_offline_check PRIVATE "${ORT_LIBRARY}")

# Opt-in native telemetry + policy inference and separate timed deployment target.
option(DREAMER_ENABLE_SHADOW "Build native Lite3 shadow and deployment targets (ARM only)" OFF)
if(DREAMER_ENABLE_SHADOW)
    if(NOT platform STREQUAL "arm")
        message(FATAL_ERROR "Shadow inference must target native Lite3 ARM")
    endif()
    set(SDK_ROOT "${repo}/third_party/Lite3_MotionSDK" CACHE PATH "Vendor SDK directory")
    set(SDK_LIB "${SDK_ROOT}/lib/libdeeprobotics_legged_sdk_aarch64.so")
    if(NOT EXISTS "${SDK_LIB}" OR NOT EXISTS "${SDK_ROOT}/include/receiver.h")
        message(FATAL_ERROR "Missing native MotionSDK at ${SDK_ROOT}; set SDK_ROOT to the reviewed installation")
    endif()
    # The installed SDK has been disassembled: Receiver() starts Work().
    # Do not silently use the different SDK shipped with the repository.
    file(SHA256 "${SDK_LIB}" SDK_SHA256)
    if(NOT SDK_SHA256 STREQUAL "a5fe3affebb5841840f012da19ebbb21da70d5b0daf47747ee60deebca085c7e")
        message(FATAL_ERROR "Unreviewed MotionSDK at ${SDK_LIB} (SHA256 ${SDK_SHA256}); set SDK_ROOT to the reviewed installation. Do not bypass the hash check.")
    endif()
    find_package(Threads REQUIRED)
    add_executable(dreamer_shadow
        "${repo}/run_policy/lite3_dreamer_policy.cpp" dreamer_shadow.cpp)
    set_target_properties(dreamer_shadow PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON
        BUILD_RPATH "${ONNX_RUNTIME_ROOT}/lib;${SDK_ROOT}/lib")
    target_compile_definitions(dreamer_shadow PRIVATE DREAMER_OFFLINE_ONLY=1 DREAMER_SHADOW_ONLY=1)
    target_include_directories(dreamer_shadow PRIVATE
        "${repo}/types" "${repo}/run_policy" "${EIGEN_ROOT}" "${ONNX_RUNTIME_ROOT}/include"
        "${SDK_ROOT}/include" "${SDK_ROOT}/include/common")
    target_link_libraries(dreamer_shadow PRIVATE "${ORT_LIBRARY}" "${SDK_LIB}" Threads::Threads)

    # Deployment executable includes read-only inspection and a site-approved timed
    # motion path. Building it or passing numeric checks is not motion clearance.
    add_executable(dreamer_deploy
        "${repo}/run_policy/lite3_dreamer_policy.cpp"
        "${repo}/state_machine/parameters/lite3_control_parameters.cpp"
        dreamer_shadow.cpp dreamer_motion_release.cpp)
    set_target_properties(dreamer_deploy PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON
        BUILD_RPATH "${ONNX_RUNTIME_ROOT}/lib;${SDK_ROOT}/lib")
    target_compile_definitions(dreamer_deploy PRIVATE
        DREAMER_OFFLINE_ONLY=1 DREAMER_SHADOW_ONLY=1 DREAMER_DEPLOY_PREPARE=1)
    target_include_directories(dreamer_deploy PRIVATE
        "${repo}/types" "${repo}/run_policy" "${EIGEN_ROOT}" "${ONNX_RUNTIME_ROOT}/include"
        "${SDK_ROOT}/include" "${SDK_ROOT}/include/common"
        "${repo}/state_machine" "${repo}/utils"
        "${repo}/interface/robot" "${repo}/interface/user_command")
    target_link_libraries(dreamer_deploy PRIVATE "${ORT_LIBRARY}" "${SDK_LIB}" Threads::Threads)
endif()
