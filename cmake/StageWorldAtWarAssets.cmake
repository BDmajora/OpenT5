cmake_minimum_required(VERSION 3.16)

if(NOT IS_DIRECTORY "${source}/main" OR NOT IS_DIRECTORY "${source}/zone")
    message(FATAL_ERROR "World at War data folder must contain main/ and zone/: ${source}")
endif()

file(GLOB_RECURSE main_files LIST_DIRECTORIES false RELATIVE "${source}"
    "${source}/main/*.[iI][wW][dD]"
    "${source}/main/*.[iI][wW][iI]"
    "${source}/main/*.[wW][aA][vV]"
    "${source}/main/*.[aA][cC][cC][uU]")
file(GLOB common_zones LIST_DIRECTORIES false RELATIVE "${source}" "${source}/zone/*/common.ff")
if(NOT main_files OR NOT common_zones)
    message(FATAL_ERROR "World at War data folder is missing the fallback assets or common fastfile: ${source}")
endif()

set(files ${main_files} ${common_zones})
foreach(common_zone IN LISTS common_zones)
    get_filename_component(zone_dir "${common_zone}" DIRECTORY)
    foreach(zone IN ITEMS common_mp nazi_zombie_factory nazi_zombie_sumpf nazi_zombie_prototype)
        if(EXISTS "${source}/${zone_dir}/${zone}.ff")
            list(APPEND files "${zone_dir}/${zone}.ff")
        endif()
    endforeach()
endforeach()

foreach(path IN LISTS files)
    set(staged_file "${destination}/${path}")
    get_filename_component(parent "${staged_file}" DIRECTORY)
    file(MAKE_DIRECTORY "${parent}")
    if(EXISTS "${staged_file}" AND NOT IS_SYMLINK "${staged_file}")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${source}/${path}" "${staged_file}"
            RESULT_VARIABLE difference)
        if(difference EQUAL 0)
            continue()
        endif()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy "${source}/${path}" "${staged_file}.staging"
        RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "Could not stage World at War dependency: ${path}")
    endif()
    file(RENAME "${staged_file}.staging" "${staged_file}")
endforeach()
