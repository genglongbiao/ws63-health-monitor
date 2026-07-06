set(SOURCES_LIST
    ${CMAKE_CURRENT_SOURCE_DIR}/main.c
)

set(HEADER_LIST
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/config
    ${CMAKE_CURRENT_SOURCE_DIR}/cloud
    ${CMAKE_CURRENT_SOURCE_DIR}/wifi
    ${CMAKE_CURRENT_SOURCE_DIR}/sle
    ${CMAKE_CURRENT_SOURCE_DIR}/sle/sle_uart_server
    ${CMAKE_CURRENT_SOURCE_DIR}/sle/sle_uart_client
)

if(DEFINED CONFIG_BOARD_ROLE_MASTER)
    list(APPEND SOURCES_LIST
        ${CMAKE_CURRENT_SOURCE_DIR}/mpu6050_bsp.c
        ${CMAKE_CURRENT_SOURCE_DIR}/jq8900_bsp.c
        ${CMAKE_CURRENT_SOURCE_DIR}/light_led_bsp.c
        ${CMAKE_CURRENT_SOURCE_DIR}/max30102_bsp.c
        ${CMAKE_CURRENT_SOURCE_DIR}/max30102_algorithm.c
        ${CMAKE_CURRENT_SOURCE_DIR}/wifi/wifi_connect.c
        ${CMAKE_CURRENT_SOURCE_DIR}/cloud/uart_dtu_transport.c
        ${CMAKE_CURRENT_SOURCE_DIR}/sle/sle_board.c
        ${CMAKE_CURRENT_SOURCE_DIR}/sle/sle_uart_server/sle_uart_server.c
        ${CMAKE_CURRENT_SOURCE_DIR}/sle/sle_uart_server/sle_uart_server_adv.c
    )
elseif(DEFINED CONFIG_BOARD_ROLE_KEY)
    list(APPEND SOURCES_LIST
        ${CMAKE_CURRENT_SOURCE_DIR}/sle/sle_board.c
        ${CMAKE_CURRENT_SOURCE_DIR}/sle/sle_key.c
        ${CMAKE_CURRENT_SOURCE_DIR}/sle/sle_uart_client/sle_uart_client.c
    )
else()
    list(APPEND SOURCES_LIST
        ${CMAKE_CURRENT_SOURCE_DIR}/mpu6050_bsp.c
        ${CMAKE_CURRENT_SOURCE_DIR}/jq8900_bsp.c
        ${CMAKE_CURRENT_SOURCE_DIR}/light_led_bsp.c
        ${CMAKE_CURRENT_SOURCE_DIR}/max30102_bsp.c
        ${CMAKE_CURRENT_SOURCE_DIR}/max30102_algorithm.c
        ${CMAKE_CURRENT_SOURCE_DIR}/wifi/wifi_connect.c
        ${CMAKE_CURRENT_SOURCE_DIR}/cloud/uart_dtu_transport.c
    )
endif()

if(NOT DEFINED CONFIG_BOARD_ROLE_KEY)
    if(NOT "mqtt" IN_LIST RAM_COMPONENT)
        list(APPEND RAM_COMPONENT mqtt)
        set(RAM_COMPONENT "${RAM_COMPONENT}" CACHE INTERNAL "" FORCE)
    endif()
endif()

set(SOURCES "${SOURCES}" ${SOURCES_LIST} PARENT_SCOPE)
set(PUBLIC_HEADER "${PUBLIC_HEADER}" ${HEADER_LIST} PARENT_SCOPE)
