cmake_minimum_required(VERSION 3.20)
project(KCD2DiceSolver LANGUAGES CXX)

add_library(dice_solver solver.cpp)
target_compile_features(dice_solver PUBLIC cxx_std_20)
target_include_directories(dice_solver PUBLIC .)

add_executable(dice_solver_cli cli.cpp)
target_link_libraries(dice_solver_cli PRIVATE dice_solver)

if(MSVC)
    target_compile_options(dice_solver PRIVATE /W4 /permissive-)
    target_compile_options(dice_solver_cli PRIVATE /W4 /permissive-)
else()
    target_compile_options(dice_solver PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(dice_solver_cli PRIVATE -Wall -Wextra -Wpedantic)
endif()
