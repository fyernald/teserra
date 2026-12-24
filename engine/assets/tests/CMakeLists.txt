teserra_add_test(assets
    SOURCES
        achievements_file_test.cpp
        aseprite_test.cpp
        asset_fallback_test.cpp
        asset_hot_reload_test.cpp
        asset_id_test.cpp
        asset_info_test.cpp
        asset_load_async_test.cpp
        asset_loader_test.cpp
        asset_registry_test.cpp
        atlas_test.cpp
        gltf_test.cpp
        image_test.cpp
        import_settings_test.cpp
        json_test.cpp
        json_writer_test.cpp
        mount_table_test.cpp
        pack_file_test.cpp
        presence_file_test.cpp
        save_data_test.cpp
        tiled_test.cpp
    DEPENDS assets
)

# Every public header compiles on its own and keeps stb_image, yyjson and LZ4 out.
teserra_add_header_check(assets)
