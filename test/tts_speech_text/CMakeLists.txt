add_executable(TtsSpeechTextTest TtsSpeechTextTest.cpp ${REPO_ROOT}/src/tts/SpeechText.cpp)
target_link_libraries(TtsSpeechTextTest PRIVATE crosspoint_test_common GTest::gtest_main)
target_include_directories(TtsSpeechTextTest PRIVATE ${REPO_ROOT}/src)
gtest_discover_tests(TtsSpeechTextTest)
