dot_add_client(update TARGET UpdateClient
    SOURCES installer.cpp task.cpp updates.cpp
    HEADERS installer.h task.h updates.h
)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
