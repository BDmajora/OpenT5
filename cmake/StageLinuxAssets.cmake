if(NOT IS_DIRECTORY "${source}/main" OR NOT IS_DIRECTORY "${source}/zone"
   OR NOT EXISTS "${source}/localization.txt")
    message(FATAL_ERROR "Game data folder must contain main/, zone/, and localization.txt: ${source}")
endif()

file(COPY "${source}/main" "${source}/zone" DESTINATION "${destination}"
     FILES_MATCHING
     PATTERN "*.[iI][wW][dD]"
     PATTERN "*.[bB][iI][kK]"
     PATTERN "*.[fF][fF]")
file(COPY "${source}/localization.txt" DESTINATION "${destination}")
