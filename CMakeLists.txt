CMAKE_MINIMUM_REQUIRED(VERSION 3.15)
PROJECT(softvector)

SET(CMAKE_CXX_STANDARD 20)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_EXPORT_COMPILE_COMMANDS ON)

IF(NOT TARGET_NAME)
    SET(TARGET_NAME soft)
ENDIF()

STRING(TOLOWER ${TARGET_NAME} TARGET_NAME)
SET(TARGET_PLATFORM_NAME riscv CACHE STRING "No Target Architecture specified. Assuming softvector for riscv (RVV).")

########### options ##################

OPTION(SOFTVECTOR_SHARED "Build softvector as a shared library (else static)" ON)

# By default, softvector builds and links its bundled softfloat (spike's
# softfloat). A project that has its own softfloat can use that instead, which
# avoids two copies of softfloat (and of its global state, e.g. the exception
# flags and rounding mode) in one program.
OPTION(SOFTVECTOR_BUNDLED_SOFTFLOAT "Build and link the bundled (spike) softfloat" ON)
# Only used if SOFTVECTOR_BUNDLED_SOFTFLOAT is OFF:
#   SOFTVECTOR_SOFTFLOAT_TARGET:     softfloat target to link. Its include
#                                    directories must provide softfloat.h,
#                                    internals.h, specialize.h and platform.h.
#   SOFTVECTOR_SOFTFLOAT_EXT_HEADER: header that declares the functions of
#                                    spike's softfloat that Berkeley softfloat
#                                    lacks (f*_classify, f*_max, f*_min,
#                                    f*_recip7, f*_rsqrte7, f*_to_i16,
#                                    f*_to_ui16), which the target must define.
SET(SOFTVECTOR_SOFTFLOAT_TARGET "" CACHE STRING "softfloat target, if SOFTVECTOR_BUNDLED_SOFTFLOAT is OFF")
SET(SOFTVECTOR_SOFTFLOAT_EXT_HEADER "" CACHE STRING "Header declaring the spike softfloat extensions, if SOFTVECTOR_BUNDLED_SOFTFLOAT is OFF")

# Needed by simulators that run several harts on threads of their own. Slower, and
# only for the bundled softfloat.
OPTION(SOFTVECTOR_THREAD_LOCAL "One FP rounding mode and set of exception flags per thread" OFF)

# For the library and everything that links it (the tests), not for softfloat
SET(SOFTVECTOR_SANITIZE "" CACHE STRING "Build with -fsanitize=<value>, e.g. address,undefined")

########### softvector lib ############

IF(WIN32)
    SET(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
ENDIF()

IF(SOFTVECTOR_SHARED)
    SET(SOFTVECTOR_LIBRARY_TYPE SHARED)
ELSE()
    SET(SOFTVECTOR_LIBRARY_TYPE STATIC)
ENDIF()

ADD_LIBRARY(${PROJECT_NAME} ${SOFTVECTOR_LIBRARY_TYPE}
    src/target/${TARGET_PLATFORM_NAME}/softvector.cpp
    src/target/${TARGET_PLATFORM_NAME}/softmatrix.cpp
    src/target/${TARGET_PLATFORM_NAME}/vector/load_store.cpp
    src/vpu/softvector-element.cpp
    src/vpu/softvector-vector.cpp
    src/vpu/softvector-register.cpp
    src/target/${TARGET_PLATFORM_NAME}/base/base.cpp
    src/target/${TARGET_PLATFORM_NAME}/lsu/lsu.cpp
    src/target/${TARGET_PLATFORM_NAME}/arithmetic/softfloat-extension.cpp
    ${TARGET_SRCS}
)

IF(SOFTVECTOR_SANITIZE)
    TARGET_COMPILE_OPTIONS(${PROJECT_NAME} PUBLIC
        -fsanitize=${SOFTVECTOR_SANITIZE} -fno-sanitize-recover=all -fno-omit-frame-pointer
    )
    TARGET_LINK_OPTIONS(${PROJECT_NAME} PUBLIC -fsanitize=${SOFTVECTOR_SANITIZE})
ENDIF()

# SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -fstrict-aliasing -Werror")
SET(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -Ofast")

IF(SOFTVECTOR_BUNDLED_SOFTFLOAT)
    MESSAGE(STATUS "softvector: using bundled softfloat")
    ADD_SUBDIRECTORY(lib)
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} PUBLIC sv-sf)
    IF(SOFTVECTOR_THREAD_LOCAL)
        TARGET_COMPILE_DEFINITIONS(sv-sf PUBLIC SOFTVECTOR_THREAD_LOCAL)
    ENDIF()
ELSE()
    IF(NOT TARGET "${SOFTVECTOR_SOFTFLOAT_TARGET}")
        MESSAGE(FATAL_ERROR "softvector: SOFTVECTOR_BUNDLED_SOFTFLOAT is OFF, but SOFTVECTOR_SOFTFLOAT_TARGET "
                            "('${SOFTVECTOR_SOFTFLOAT_TARGET}') is not a target")
    ENDIF()
    IF(NOT SOFTVECTOR_SOFTFLOAT_EXT_HEADER)
        MESSAGE(FATAL_ERROR "softvector: SOFTVECTOR_BUNDLED_SOFTFLOAT is OFF, but SOFTVECTOR_SOFTFLOAT_EXT_HEADER is not set")
    ENDIF()
    MESSAGE(STATUS "softvector: using softfloat target ${SOFTVECTOR_SOFTFLOAT_TARGET}")
    TARGET_LINK_LIBRARIES(${PROJECT_NAME} PUBLIC ${SOFTVECTOR_SOFTFLOAT_TARGET})
    TARGET_COMPILE_DEFINITIONS(${PROJECT_NAME} PRIVATE
        SOFTVECTOR_SOFTFLOAT_EXT_HEADER="${SOFTVECTOR_SOFTFLOAT_EXT_HEADER}"
    )
ENDIF()

# Also for projects that use the C++ headers
TARGET_COMPILE_FEATURES(${PROJECT_NAME} PUBLIC cxx_std_20)

TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME} PUBLIC
    include/target/${TARGET_PLATFORM_NAME}
    include/target/${TARGET_PLATFORM_NAME}/${TARGET_NAME}
    ${TARGET_INCLUDES}
    include/
)

INCLUDE_DIRECTORIES(include/target/riscv)

########### INSTALLATION ############

#INSTALL(FILES ${PROJECT_SOURCE_DIR}/include/target/${TARGET_PLATFORM_NAME}/${TARGET_NAME}/${PROJECT_NAME}.h DESTINATION ${TARGET_PLATFORM_NAME}_${TARGET_NAME})
INSTALL(TARGETS ${PROJECT_NAME} DESTINATION ${TARGET_PLATFORM_NAME})
INSTALL(FILES ${PROJECT_SOURCE_DIR}/include/target/${TARGET_PLATFORM_NAME}/${PROJECT_NAME}.h DESTINATION ${TARGET_PLATFORM_NAME})

########### DOCU ####################

OPTION(SOFTVECTOR_BUILD_DOC "Build doc target for SoftVector project" ON)
SET(DOX_LOCATIONS ${DOX_LOCATIONS} ${PROJECT_SOURCE_DIR}/include)
SET(DOX_LOCATIONS ${DOX_LOCATIONS} ${PROJECT_SOURCE_DIR}/src)
IF(SOFTVECTOR_BUILD_DOC)
    FIND_PACKAGE(Doxygen)
    IF(DOXYGEN_FOUND)
        STRING(REPLACE ";" " " P_DOX_LOCATIONS "${DOX_LOCATIONS}")
        CONFIGURE_FILE(${CMAKE_CURRENT_SOURCE_DIR}/doc/doxyfile.in ${CMAKE_CURRENT_BINARY_DIR}/doc/doxyfile @ONLY)
        ADD_CUSTOM_TARGET(doc_sv
            ${DOXYGEN_EXECUTABLE} doc/doxyfile
            WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
            COMMENT "Generating API documentation with Doxygen" VERBATIM
        )
    ELSE()
        MESSAGE(WARNING "Doxygen could not be found. Build target 'doc' (e.g. make doc) will not be available")
    ENDIF()
ENDIF()
########### TESTING #################

ENABLE_TESTING()
SET(TEST_BUILD OFF CACHE STRING "Include Tests in build")
IF(CMAKE_TESTING_ENABLED AND TEST_BUILD)
    FIND_PACKAGE(GTEST QUIET)
    IF(NOT GTEST_FOUND)
        INCLUDE(FetchContent)
        SET(FETCHCONTENT_QUIET FALSE)
        FetchContent_Declare(gtest_srcs
            GIT_REPOSITORY https://github.com/google/googletest.git
            GIT_PROGRESS TRUE
            GIT_TAG 063de7e9578f82b369302001269680b4b1553359 # v1.18.0
        )
        IF(NOT gtest_srcs_POPULATED)
            FetchContent_Populate(gtest_srcs)
            FetchContent_GetProperties(gtest_srcs)
            SET(GTEST_LOCATION ${gtest_srcs_SOURCE_DIR})
            SET(INSTALL_GTEST OFF CACHE PATH "Do not install GTEST - build gtest locally.")
            ADD_SUBDIRECTORY(${GTEST_LOCATION} gtest-build)
        ENDIF()
    ENDIF()
    ADD_EXECUTABLE(${PROJECT_NAME}-test
        test/target/${TARGET_PLATFORM_NAME}/${TARGET_NAME}/unit_test.cpp
    )
    TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME}-test PRIVATE
        include/target/${TARGET_PLATFORM_NAME}
        include/target/${TARGET_PLATFORM_NAME}/${TARGET_NAME}
    )
    IF(NOT GTEST_FOUND)
        TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME}-test PRIVATE
            ${GTEST_LOCATION}/
            ${GTEST_LOCATION}/googletest/include
        )
        TARGET_LINK_LIBRARIES(${PROJECT_NAME}-test PUBLIC gtest)
    ELSE()
        TARGET_INCLUDE_DIRECTORIES(${PROJECT_NAME}-test PRIVATE
            ${GTEST_INCLUDE_DIR}/
        )
        TARGET_LINK_LIBRARIES(${PROJECT_NAME}-test GTest::GTest)
    ENDIF()

    TARGET_LINK_LIBRARIES(${PROJECT_NAME}-test PUBLIC ${PROJECT_NAME})

	ADD_TEST(NAME unit_test
		COMMAND ${PROJECT_NAME}-test --golden "${CMAKE_CURRENT_SOURCE_DIR}/test/target/${TARGET_PLATFORM_NAME}/golden/" --log "${CMAKE_BINARY_DIR}/log/"
		WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
	)

    ADD_TEST(NAME matrix_test
        COMMAND ./matrix-test
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )

	# Add manual matrix test for now
	ADD_EXECUTABLE(matrix-test test/target/${TARGET_PLATFORM_NAME}/${TARGET_NAME}/matrix_test.cpp)
	TARGET_INCLUDE_DIRECTORIES(matrix-test PRIVATE
		include/target/${TARGET_PLATFORM_NAME}
		include/target/${TARGET_PLATFORM_NAME}/${TARGET_NAME}
	)
	TARGET_LINK_LIBRARIES(matrix-test PUBLIC ${PROJECT_NAME})
ENDIF()

# Tests of the C interface against the specification (test/target/riscv/vector), one test per suite. They replace
# the tests above step by step.
OPTION(SOFTVECTOR_BUILD_TESTS "Build the tests against the specification" OFF)
IF(SOFTVECTOR_BUILD_TESTS)
    SET(SOFTVECTOR_TEST_DIR test/target/${TARGET_PLATFORM_NAME}/vector)
    ADD_EXECUTABLE(softvector-reference-test
        ${SOFTVECTOR_TEST_DIR}/harness.cpp
        ${SOFTVECTOR_TEST_DIR}/vtype.cpp
        ${SOFTVECTOR_TEST_DIR}/load_store.cpp
    )
    TARGET_LINK_LIBRARIES(softvector-reference-test PRIVATE ${PROJECT_NAME})
    FOREACH(suite vtype load_store)
        ADD_TEST(NAME softvector.${suite} COMMAND softvector-reference-test ${suite})
    ENDFOREACH()
ENDIF()

########### BENCHMARK ###############

OPTION(SOFTVECTOR_BUILD_BENCH "Build the benchmark svbench" OFF)
IF(SOFTVECTOR_BUILD_BENCH)
    ADD_EXECUTABLE(svbench benchmark/bench.cpp)
    TARGET_LINK_LIBRARIES(svbench PRIVATE ${PROJECT_NAME})
    # Only that it runs
    ADD_TEST(NAME softvector.bench COMMAND svbench --rounds 1)
ENDIF()
