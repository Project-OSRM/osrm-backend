file(GLOB RTreeBenchmarkSources static_rtree.cpp)
file(GLOB MatchBenchmarkSources match.cpp)
file(GLOB AliasBenchmarkSources alias.cpp)
file(GLOB PackedVectorBenchmarkSources packed_vector.cpp)

add_executable(rtree-bench
	EXCLUDE_FROM_ALL
	${RTreeBenchmarkSources}
    $<TARGET_OBJECTS:UTIL>)

target_include_directories(rtree-bench
	PUBLIC
	${PROJECT_SOURCE_DIR}/unit_tests)

target_link_libraries(rtree-bench
	osrm_store
	${BOOST_BASE_LIBRARIES}
	${CMAKE_THREAD_LIBS_INIT}
	${TBB_LIBRARIES}
	${MAYBE_SHAPEFILE}
	LibArchive::LibArchive)


add_executable(match-bench
	EXCLUDE_FROM_ALL
	${MatchBenchmarkSources}
	$<TARGET_OBJECTS:UTIL>)

target_link_libraries(match-bench
	osrm
	${BOOST_BASE_LIBRARIES}
	${CMAKE_THREAD_LIBS_INIT}
	${TBB_LIBRARIES}
	${MAYBE_SHAPEFILE})

add_executable(route-bench
	EXCLUDE_FROM_ALL
	route.cpp
	$<TARGET_OBJECTS:UTIL>)


target_link_libraries(route-bench
	osrm
	${BOOST_BASE_LIBRARIES}
	${CMAKE_THREAD_LIBS_INIT}
	${TBB_LIBRARIES}
	${MAYBE_SHAPEFILE})

add_executable(bench
	EXCLUDE_FROM_ALL
	bench.cpp
	$<TARGET_OBJECTS:UTIL>)

target_link_libraries(bench
	osrm
	${BOOST_BASE_LIBRARIES}
	${CMAKE_THREAD_LIBS_INIT}
	${TBB_LIBRARIES}
	${MAYBE_SHAPEFILE})

add_executable(json-render-bench
	EXCLUDE_FROM_ALL
	json_render.cpp
	$<TARGET_OBJECTS:UTIL>)

target_link_libraries(json-render-bench
	osrm
	${BOOST_BASE_LIBRARIES}
	${CMAKE_THREAD_LIBS_INIT}
	${TBB_LIBRARIES}
	${MAYBE_SHAPEFILE})

add_executable(alias-bench
	EXCLUDE_FROM_ALL
    ${AliasBenchmarkSources}
	$<TARGET_OBJECTS:UTIL>)

target_link_libraries(alias-bench
	osrm_store
	${BOOST_BASE_LIBRARIES}
	${CMAKE_THREAD_LIBS_INIT}
	${TBB_LIBRARIES}
	${MAYBE_SHAPEFILE})

add_executable(packedvector-bench
	EXCLUDE_FROM_ALL
  ${PackedVectorBenchmarkSources}
	$<TARGET_OBJECTS:UTIL>)

target_link_libraries(packedvector-bench
	osrm_store
	${BOOST_BASE_LIBRARIES}
	${CMAKE_THREAD_LIBS_INIT}
	${TBB_LIBRARIES}
  ${MAYBE_SHAPEFILE})

add_executable(storage-bench
	EXCLUDE_FROM_ALL
	storage.cpp
	$<TARGET_OBJECTS:UTIL>)

target_link_libraries(storage-bench
	osrm_store
	${BOOST_BASE_LIBRARIES}
	${CMAKE_THREAD_LIBS_INIT}
	${TBB_LIBRARIES}
	${MAYBE_SHAPEFILE})


if(BUILD_AS_SUBPROJECT)
  add_custom_target(osrm_benchmarks
	DEPENDS
	rtree-bench
	packedvector-bench
	match-bench
	route-bench
	bench
  storage-bench
	json-render-bench
	alias-bench)
else()
  add_custom_target(benchmarks
	DEPENDS
	rtree-bench
	packedvector-bench
	match-bench
	route-bench
	bench
  storage-bench
	json-render-bench
	alias-bench)
endif()

file(GLOB AreaGeodesicBenchmarkSources area_geodesic.cpp)

add_executable(area-geodesic-bench
	EXCLUDE_FROM_ALL
	${AreaGeodesicBenchmarkSources}
	$<TARGET_OBJECTS:UTIL>)

target_link_libraries(area-geodesic-bench
	osrm
	${BOOST_BASE_LIBRARIES}
	${CMAKE_THREAD_LIBS_INIT}
	${TBB_LIBRARIES}
	${MAYBE_SHAPEFILE}
	LibArchive::LibArchive)

add_executable(isochrone-road-geometry-bench
  EXCLUDE_FROM_ALL
  isochrone_road_geometry.cpp
  $<TARGET_OBJECTS:UTIL>)

target_link_libraries(isochrone-road-geometry-bench
  osrm
  ${BOOST_BASE_LIBRARIES}
  ${CMAKE_THREAD_LIBS_INIT}
  ${TBB_LIBRARIES}
  ${MAYBE_SHAPEFILE}
  LibArchive::LibArchive)
