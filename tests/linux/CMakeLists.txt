include(CTest)

add_executable(simple simple.cpp)
target_link_libraries(simple coro gtest_main)
add_test(NAME simple COMMAND simple)
set_tests_properties(simple PROPERTIES TIMEOUT 2)

add_executable(stop stop.cpp)
target_link_libraries(stop coro gtest_main)
add_test(NAME stop COMMAND stop)
set_tests_properties(stop PROPERTIES TIMEOUT 2)

add_executable(timeout timeout.cpp)
target_link_libraries(timeout coro gtest_main)
add_test(NAME timeout COMMAND timeout)
set_tests_properties(timeout PROPERTIES TIMEOUT 2)

add_executable(coro_all coro_all.cpp)
target_link_libraries(coro_all coro gtest_main)
add_test(NAME coro_all COMMAND coro_all)
set_tests_properties(coro_all PROPERTIES TIMEOUT 2)

add_executable(latch latch.cpp)
target_link_libraries(latch coro gtest_main)
add_test(NAME latch COMMAND latch)
set_tests_properties(latch PROPERTIES TIMEOUT 2)

add_executable(mutex mutex.cpp)
target_link_libraries(mutex coro gtest_main)
add_test(NAME mutex COMMAND mutex)
set_tests_properties(mutex PROPERTIES TIMEOUT 2)

add_executable(lifetime lifetime.cpp)
target_link_libraries(lifetime coro gtest_main)
add_test(NAME lifetime COMMAND lifetime)
set_tests_properties(lifetime PROPERTIES TIMEOUT 2)

add_executable(cross cross.cpp)
target_link_libraries(cross coro gtest_main)
add_test(NAME cross COMMAND cross)
set_tests_properties(cross PROPERTIES TIMEOUT 2)

add_executable(pipe pipe.cpp)
target_link_libraries(pipe coro gtest_main)
add_test(NAME pipe COMMAND pipe)
set_tests_properties(pipe PROPERTIES TIMEOUT 2)

add_executable(task_or_value task_or_value.cpp)
target_link_libraries(task_or_value coro gtest_main)
add_test(NAME task_or_value COMMAND task_or_value)
set_tests_properties(task_or_value PROPERTIES TIMEOUT 2)

add_executable(context context.cpp)
target_link_libraries(context coro gtest_main)
add_test(NAME context COMMAND context)
set_tests_properties(context PROPERTIES TIMEOUT 2)

add_executable(stop_callbacks stop_callbacks.cpp)
target_link_libraries(stop_callbacks coro gtest_main)
add_test(NAME stop_callbacks COMMAND stop_callbacks)
set_tests_properties(stop_callbacks PROPERTIES TIMEOUT 2)

add_executable(channel channel.cpp)
target_link_libraries(channel coro gtest_main)
add_test(NAME channel COMMAND channel)
set_tests_properties(channel PROPERTIES TIMEOUT 5)

add_executable(signal_race signal_race.cpp)
target_link_libraries(signal_race coro gtest_main)
add_test(NAME signal_race COMMAND signal_race)
set_tests_properties(signal_race PROPERTIES TIMEOUT 10)

add_executable(webgpu webgpu.cpp)
target_link_libraries(webgpu coro gtest_main dawn::webgpu_dawn)
add_test(NAME webgpu COMMAND webgpu)
set_tests_properties(webgpu PROPERTIES TIMEOUT 30)
