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

int
main(int argc, char **argv) {
    // Keeps the config of the user out of the test
    g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
    g_test_add_func("/FSearch/config/index_flags", test_index_flags);
    return g_test_run();
}
