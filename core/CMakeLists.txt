add_library(ff_core STATIC src/type.cpp src/id_generator.cpp)
target_include_directories(ff_core PUBLIC include)
target_compile_features(ff_core PUBLIC cxx_std_20)