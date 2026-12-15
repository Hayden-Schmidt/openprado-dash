cmake_minimum_required(VERSION 3.16)
# firmware/gui is a sibling of main, not nested under it.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/gui")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(PROJECT_VER "0.1.0") # avoids git-describe (repo may have no commits yet)
project(pradodash)
