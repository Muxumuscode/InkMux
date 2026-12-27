add_executable(XRayTest
  XRayTest.cpp
  ${REPO_ROOT}/lib/XRay/XRayIndex.cpp
  ${REPO_ROOT}/lib/XRay/XRaySidecar.cpp
  ${REPO_ROOT}/lib/XRay/XRayText.cpp
  ${REPO_ROOT}/lib/XRay/XRayWordCounter.cpp
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/src/StreamingJsonParser.cpp
)

target_include_directories(XRayTest PRIVATE
  ${REPO_ROOT}/lib/XRay
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/freeink-sdk/libs/network/JsonSax/include
)

target_link_libraries(XRayTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(XRayTest)
