add_library(mm-vfs STATIC src/content_vfs.c src/stock_content.c)
set_target_properties(mm-vfs PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_include_directories(mm-vfs PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")

add_library(mm-native-content STATIC src/native_content.c)
set_target_properties(mm-native-content PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_link_libraries(mm-native-content PUBLIC mm-vfs mm-native-files PRIVATE mm-native-input)
