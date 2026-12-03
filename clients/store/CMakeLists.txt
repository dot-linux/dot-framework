dot_add_client(store TARGET StoreClient
    SOURCES apps.cpp catalog.cpp
    HEADERS apps.h catalog.h
    LIBRARIES Dot::UpdateClient
)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
