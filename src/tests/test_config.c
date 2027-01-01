#include "fsearch_config.h"

#include <glib.h>
#include <glib/gstdio.h>

static void
test_index_flags(void) {
    g_autofree FsearchConfig *config = calloc(1, sizeof(FsearchConfig));
    g_assert_true(config_load_default(config));
    g_assert_cmpint(config_get_index_flags(config), ==, DATABASE_INDEX_PROPERTY_FLAG_DEFAULT);

    FsearchConfig *changed = config_copy(config);
    g_assert_false(config_cmp(config, changed).database_config_changed);
    const FsearchDatabaseIndexPropertyFlags all = DATABASE_INDEX_PROPERTY_FLAG_DEFAULT
                                                | DATABASE_INDEX_PROPERTY_FLAG_OPTIONAL;
    config_set_index_flags(changed, all);
    g_assert_cmpint(config_get_index_flags(changed), ==, all);
    // The app only starts a new scan when this is set
    g_assert_true(config_cmp(config, changed).database_config_changed);

    g_assert_true(config_make_dir());
    g_assert_true(config_save(changed));
    config_free(changed);

    FsearchConfig *loaded = calloc(1, sizeof(FsearchConfig));
    g_assert_true(config_load(loaded));
    g_assert_cmpint(config_get_index_flags(loaded), ==, all);
    config_free(loaded);
    config_free(g_steal_pointer(&config));
}

static FsearchConfig *
load_config(const char *text) {
    g_assert_true(config_make_dir());
    char dir[4096] = "";
    config_build_dir(dir, sizeof(dir));
    g_autofree char *path = g_strconcat(dir, "/lsearch.conf", NULL);
    g_assert_true(g_file_set_contents(path, text, -1, NULL));
    FsearchConfig *config = calloc(1, sizeof(FsearchConfig));
    g_assert_true(config_load(config));
    return config;
}

static void
test_style(void) {
    // From before there was a Windows style: the old defaults don't stay
    g_autoptr(FsearchConfig) old = load_config("[Interface]\nshow_filter=true\nshow_extension_column=true\n");
    g_assert_true(old->windows_style);
    g_assert_false(old->show_filter);
    g_assert_false(old->show_extension_column);
    g_assert_cmpint(config_get_size_format(old), ==, FSEARCH_SIZE_FORMAT_KB);

    // Only once, afterwards it's the choice of the user
    old->show_filter = true;
    g_assert_true(config_save(old));
    g_autoptr(FsearchConfig) loaded = calloc(1, sizeof(FsearchConfig));
    g_assert_true(config_load(loaded));
    g_assert_true(loaded->show_filter);

    g_autoptr(FsearchConfig) automatic = load_config("[Interface]\nsize_format=0\nshow_base_2_units=true\n");
    g_assert_cmpint(config_get_size_format(automatic), ==, FSEARCH_SIZE_FORMAT_BINARY);
}

static void
test_home(void) {
    // Nothing is set at first, so new windows keep the last values
    g_autoptr(FsearchConfig) config = load_config("");
    g_assert_cmpint(config->home_match_case, ==, CONFIG_HOME_LAST_VALUE);
    g_assert_cmpint(config->home_view, ==, -1);
    g_assert_null(config->home_search);

    config->home_match_case = CONFIG_HOME_ENABLED;
    config->home_search = g_strdup("ext:txt");
    g_autoptr(FsearchConfig) copy = config_copy(config);
    g_assert_true(config_save(copy));
    g_autoptr(FsearchConfig) loaded = calloc(1, sizeof(FsearchConfig));
    g_assert_true(config_load(loaded));
    g_assert_cmpint(loaded->home_match_case, ==, CONFIG_HOME_ENABLED);
    g_assert_cmpstr(loaded->home_search, ==, "ext:txt");
}

static void
test_size_format(void) {
    const struct {
        off_t size;
        FsearchSizeFormat format;
        const char *text;
    } tests[] = {
        {0, FSEARCH_SIZE_FORMAT_KB, "0 KB"},
        {1, FSEARCH_SIZE_FORMAT_KB, "1 KB"},
        {1024, FSEARCH_SIZE_FORMAT_KB, "1 KB"},
        {1025, FSEARCH_SIZE_FORMAT_KB, "2 KB"},
        {512, FSEARCH_SIZE_FORMAT_BYTES, "512"},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(tests); ++i) {
        g_autofree char *text = fsearch_file_utils_get_size_formatted(tests[i].size, tests[i].format);
        g_assert_cmpstr(text, ==, tests[i].text);
    }
}

int
main(int argc, char **argv) {
    // Keeps the config of the user out of the test
    g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
    g_test_add_func("/FSearch/config/index_flags", test_index_flags);
    g_test_add_func("/FSearch/config/style", test_style);
    g_test_add_func("/FSearch/config/home", test_home);
    g_test_add_func("/FSearch/config/size_format", test_size_format);
    return g_test_run();
}
