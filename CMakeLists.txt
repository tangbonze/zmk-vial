if(CONFIG_FT_VIAL)
  target_sources(app PRIVATE src/ft_vial.c src/ft_vial_keycodes.c src/ft_vial_dynamic.c
                             src/ft_vial_ko.c src/ft_vial_qs.c)
  target_sources_ifdef(CONFIG_FT_VIAL_BLE app PRIVATE src/ft_vial_ble.c)
  target_sources_ifdef(CONFIG_FT_VIAL_TRACKBALL app PRIVATE src/ft_vial_trackball.c)
  # Keyboard data (ft_vial_keyboard.h): your zmk-config's config/ft_vial/<name>/ first, then this module's keyboards/<name>/
  if(DEFINED ZMK_CONFIG AND EXISTS ${ZMK_CONFIG}/ft_vial/${CONFIG_FT_VIAL_KEYBOARD})
    target_include_directories(app PRIVATE ${ZMK_CONFIG}/ft_vial/${CONFIG_FT_VIAL_KEYBOARD})
  endif()
  target_include_directories(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
                             ${CMAKE_CURRENT_SOURCE_DIR}/keyboards/${CONFIG_FT_VIAL_KEYBOARD})
endif()
