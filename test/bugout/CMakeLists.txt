cmake_minimum_required(VERSION 3.16)
# On its own (this is what CI runs), with a copy of Bugout Kit and the question list its app answers:
#   node <Bugout-Kit>/tools/retrieval/reader_cases.cjs > cases.tsv
#   cmake -S test/bugout -B build -DBUGOUT_WEB=<Bugout-Kit>/mux/web -DBUGOUT_CASES=cases.tsv
project(bugout_tests LANGUAGES CXX)
set(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
enable_testing()
include(FetchContent)
FetchContent_Declare(arduinojson GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git GIT_TAG v7.4.2 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(arduinojson)
find_package(OpenSSL REQUIRED)
add_executable(BugoutTest BugoutTest.cpp ${REPO_ROOT}/src/bugout/BugoutPack.cpp ${REPO_ROOT}/src/bugout/BugoutUpdate.cpp)
target_compile_definitions(BugoutTest PRIVATE FREEINK_DEVICE_LILYGO=1)
target_compile_features(BugoutTest PRIVATE cxx_std_20)
target_compile_options(BugoutTest PRIVATE -Wall -Wextra -Werror -Wno-deprecated-declarations -UNDEBUG)
target_include_directories(BugoutTest PRIVATE stubs ${REPO_ROOT}/src ${REPO_ROOT}/lib/Memory)
target_link_libraries(BugoutTest PRIVATE ArduinoJson OpenSSL::Crypto)
add_test(NAME BugoutTest COMMAND BugoutTest "${BUGOUT_WEB}" "${BUGOUT_CASES}")
